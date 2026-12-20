#include "NetworkDiagnostics.hpp"
#include "components/latency/RealPing.hpp"

#include <QDir>
#include <QEventLoop>
#include <QHostInfo>
#include <QNetworkProxyFactory>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimer>

namespace Qv2ray::core::probe
{
    namespace
    {
        Finding listener(const QUrl &endpoint)
        {
            if (endpoint.isEmpty())
                return { State::Skipped, "No active inbound" };
            QTcpSocket socket;
            socket.setProxy(QNetworkProxy::NoProxy);
            socket.connectToHost(endpoint.host(), endpoint.port());
            if (!socket.waitForConnected(800))
                return { State::Failed, "Not reachable · Check inbound settings" };
            return { State::Passed, QString("Listening · Port %1").arg(endpoint.port()) };
        }

        Finding systemProxy(const QUrl &http)
        {
            const auto proxies = QNetworkProxyFactory::systemProxyForQuery(QNetworkProxyQuery(QUrl("https://example.com")));
            for (const auto &proxy : proxies)
            {
                if (proxy.type() == QNetworkProxy::NoProxy || proxy.type() == QNetworkProxy::DefaultProxy)
                    continue;
                if (proxy.hostName() == http.host() && proxy.port() == http.port())
                    return { State::Passed, "Matches HTTP inbound" };
                return { State::Skipped, "Other proxy for example.com" };
            }
            return { State::Skipped, "Direct for example.com" };
        }

        Finding resolve(const QString &host, const Cancel &cancel)
        {
            QEventLoop loop;
            QTimer poll;
            Finding result{ State::Failed, "Lookup timed out" };
            const int id = QHostInfo::lookupHost(host, &loop, [&](const QHostInfo &info) {
                result = info.addresses().isEmpty() ? Finding{ State::Failed, "Lookup failed · Check system DNS" }
                                                   : Finding{ State::Passed, "Resolved" };
                loop.quit();
            });
            QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
                if (cancel->load())
                    loop.quit();
            });
            poll.start(100);
            QTimer::singleShot(3000, &loop, &QEventLoop::quit);
            loop.exec();
            QHostInfo::abortHostLookup(id);
            return result;
        }

        Finding request(const Result &result)
        {
            if (!result.error.isEmpty())
                return { State::Failed, result.error };
            return { State::Passed, QString("%1 ms").arg(result.ms) };
        }
    }

    Findings Diagnose(const Snapshot &s, const Cancel &cancel)
    {
        Findings results;
        if (cancel->load())
            return results;
        QProcess version;
        version.start(s.paths.executable, { "version" });
        results[Check::Core] = { State::Failed, "Unavailable · Check Kernel Settings" };
        if (version.waitForFinished(2500) && version.exitCode() == 0)
        {
            const auto match = QRegularExpression("^Xray ([0-9]+[.][0-9]+[.][0-9]+)").match(QString::fromUtf8(version.readLine()));
            if (match.hasMatch())
                results[Check::Core] = { State::Passed, match.captured(1) };
        }
        else
        {
            version.kill();
            version.waitForFinished(1000);
        }
        QStringList missing;
        for (auto file : { "geoip.dat", "geosite.dat", "geoip-only-cn-private.dat" })
        {
            const QFileInfo asset(QDir(s.paths.assets).filePath(file));
            if (!asset.isFile() || !asset.isReadable() || !asset.size())
                missing << file;
        }
        results[Check::Geo] = missing.isEmpty() ? Finding{ State::Passed, "All three available" }
                                               : Finding{ State::Failed, "Update Geo Rules · Missing " + missing.join(", ") };
        if (cancel->load())
            return results;
        results[Check::SystemProxy] = systemProxy(s.http);
        results[Check::Process] = s.running ? Finding{ State::Passed, "Running" } : Finding{ State::Skipped, "Disconnected" };
        results[Check::Http] = listener(s.http);
        results[Check::Socks] = listener(s.socks);
        results[Check::Routed] = results[Check::Node] = { State::Skipped, "Connect first" };
        if (s.running && !cancel->load())
        {
            results[Check::Routed] = request(TestProxy(s.http.isEmpty() ? s.socks : s.http, s.url, cancel));
            results[Check::Node] = s.node.isEmpty() ? Finding{ State::Skipped, "Requires a simple proxy profile" }
                                                   : request(TestNode(s.paths, s.node, s.url, cancel));
        }
        results[Check::DNS] = s.dns && components::latency::realping::ValidURL(s.url) && !cancel->load() ? resolve(s.url.host(), cancel)
                                                                         : Finding{ State::Skipped, "Skipped" };
        return results;
    }
}
