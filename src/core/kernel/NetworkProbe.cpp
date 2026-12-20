#include "NetworkProbe.hpp"

#include "KernelProcessLifecycle.hpp"
#include "components/latency/RealPing.hpp"
#include "xray_routing.grpc.pb.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QProcess>
#include <QTcpServer>
#include <QUuid>
#include <grpcpp/create_channel.h>
#include <grpcpp/security/credentials.h>

namespace Qv2ray::core::probe
{
    namespace
    {
        // Only serialized snapshots cross threads. Never bind the user's inbounds,
        // write credentials to disk or register the test core as the active kernel.
        class ProbeCore
        {
            QProcess process;
            QTcpServer reservation;

          public:
            ProbeCore()
            {
                reservation.setProxy(QNetworkProxy::NoProxy);
                reservation.listen(QHostAddress::LocalHost);
            }
            ~ProbeCore() { kernel::StopProcessBounded(process, 0, 1000); }
            int port() const { return reservation.serverPort(); }

            QString start(const kernel::KernelPaths &paths, const QJsonObject &config, const Cancel &cancel)
            {
                if (!reservation.isListening())
                    return "No available loopback port";
                if (cancel->load())
                    return "Cancelled";
                auto env = QProcessEnvironment::systemEnvironment();
                env.insert("XRAY_LOCATION_ASSET", paths.assets);
                env.insert("v2ray.location.asset", paths.assets);
                process.setProcessEnvironment(env);
                process.setProcessChannelMode(QProcess::MergedChannels);
                process.setProgram(paths.executable);
                process.setArguments({ "run", "-format", "json", "-c", "stdin:" });
                reservation.close();
                process.start();
                if (!kernel::StartProcessBounded(process, 2500))
                    return "Cannot start Xray. Check Kernel Settings.";
                process.write(QJsonDocument(config).toJson(QJsonDocument::Compact));
                process.closeWriteChannel();
                QElapsedTimer clock;
                clock.start();
                QByteArray log;
                while (!cancel->load() && clock.elapsed() < 6000)
                {
                    process.waitForReadyRead(60);
                    log += process.readAll();
                    if (process.state() != QProcess::Running)
                        return "Xray rejected the test configuration. Check settings and Geo files.";
                    if (log.contains("core: Xray ") && log.contains(" started"))
                        return {};
                }
                return cancel->load() ? "Cancelled" : "Xray startup timed out";
            }
        };

        QString describeRule(const QJsonObject &rule, int number)
        {
            const auto tag = rule.value("ruleTag").toString();
            auto label = QString("Rule %1").arg(number);
            if (!tag.isEmpty())
                return label + " · " + tag;
            for (const auto key : { "domain", "ip", "protocol", "port", "network", "inboundTag" })
            {
                const auto value = rule.value(key);
                if (value.isArray() && value.toArray().size() > 1)
                    return label + QString(" · %1 (%2 entries)").arg(key).arg(value.toArray().size());
                const auto first = value.isArray() ? value.toArray().at(0) : value;
                if (first.isString() || first.isDouble())
                    return label + " · " + first.toVariant().toString();
            }
            return label;
        }
    }

    std::optional<Target> ParseTarget(QString text, bool udp)
    {
        text = text.trimmed();
        QHostAddress address(text);
        if (!address.isNull())
            return Target{ address.toString(), 443, udp };
        QUrl url(text.contains("://") ? text : "https://" + text, QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.port() == 0 ||
            (url.scheme() != "http" && url.scheme() != "https"))
            return {};
        auto host = url.host();
        if (QHostAddress(host).isNull())
            host = QString::fromLatin1(QUrl::toAce(host));
        if (host.isEmpty())
            return {};
        return Target{ host, url.port(url.scheme() == "http" ? 80 : 443), udp };
    }

    Route Inspect(const kernel::KernelPaths &paths, const QJsonObject &config, const Target &target, bool allowDNS, const Cancel &cancel)
    {
        const auto outbounds = config.value("outbounds").toArray();
        const auto routing = config.value("routing").toObject();
        const auto rules = routing.value("rules").toArray();
        if (outbounds.isEmpty() || !routing.value("balancers").toArray().isEmpty() || !routing.value("script").toString().isEmpty())
            return { "This profile requires a running balancer, script or custom outbound." };
        QJsonArray marked;
        for (const auto &entry : rules)
        {
            auto rule = entry.toObject();
            if (rule.contains("balancerTag") || rule.value("outboundTag").toString().isEmpty())
                return { "Only rules with a fixed outbound can be previewed." };
            // TestRoute returns the outbound, not the matching rule. Give each
            // rule a distinct marker without changing its conditions or order.
            rule["outboundTag"] = QString::number(marked.size());
            marked.append(rule);
        }
        QHostAddress ip(target.host);
        auto strategy = routing.value("domainStrategy").toString();
        if (strategy.isEmpty())
            strategy = "AsIs";
        const bool partial = ip.isNull() && !allowDNS && strategy.compare("AsIs", Qt::CaseInsensitive) != 0;
        ProbeCore core;
        const auto endpoint = QString("127.0.0.1:%1").arg(core.port()).toStdString();
        QJsonObject api{ { "tag", "probe" }, { "listen", QString::fromStdString(endpoint) }, { "services", QJsonArray{ "RoutingService" } } };
        QJsonObject preview{ { "rules", marked }, { "domainStrategy", partial ? QStringLiteral("AsIs") : strategy } };
        QJsonObject isolated{ { "api", api }, { "routing", preview },
                              { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "blackhole" } } } } };
        if (const auto error = core.start(paths, isolated, cancel); !error.isEmpty())
            return { error };

        namespace rpc = xray::app::router::command;
        auto stub = rpc::RoutingService::NewStub(grpc::CreateChannel(endpoint, grpc::InsecureChannelCredentials()));
        grpc::ClientContext ctx;
        ctx.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(5));
        rpc::TestRouteRequest request;
        auto query = request.mutable_routing_context();
        query->set_network(target.udp ? 3 : 2);
        query->set_target_port(target.port);
        for (const auto &item : config.value("inbounds").toArray())
        {
            const auto inbound = item.toObject();
            const auto protocol = inbound.value("protocol").toString();
            if (protocol == "socks" || (!target.udp && protocol == "http"))
            {
                query->set_inbound_tag(inbound.value("tag").toString().toStdString());
                if (protocol == "http" || target.udp)
                    break;
            }
        }
        if (ip.isNull())
            query->set_target_domain(target.host.toStdString());
        else if (ip.protocol() == QAbstractSocket::IPv4Protocol)
        {
            const auto v = ip.toIPv4Address();
            const char bytes[]{ char(v >> 24), char(v >> 16), char(v >> 8), char(v) };
            query->add_target_ips(bytes, 4);
        }
        else
        {
            const auto v = ip.toIPv6Address();
            query->add_target_ips(reinterpret_cast<const char *>(v.c), 16);
        }
        rpc::RoutingContext reply;
        const auto status = stub->TestRoute(&ctx, request, &reply);
        auto outbound = outbounds.first().toObject();
        QString label = "Default outbound";
        if (status.ok())
        {
            bool ok = false;
            const auto index = QString::fromStdString(reply.outbound_tag()).toInt(&ok);
            if (!ok || index < 0 || index >= rules.size())
                return { "Unrecognized routing response" };
            const auto rule = rules.at(index).toObject();
            label = describeRule(rule, index + 1);
            outbound = {};
            for (const auto &entry : outbounds)
                if (entry.toObject().value("tag") == rule.value("outboundTag"))
                    outbound = entry.toObject();
            if (outbound.isEmpty())
                return { "The matching rule refers to an unavailable outbound." };
        }
        else if (status.error_message().find("not enough information for making a decision") == std::string::npos)
            return { "Routing test failed or timed out. Check your Xray version." };
        const auto protocol = outbound.value("protocol").toString();
        const auto action = protocol == "freedom" ? "Direct" : protocol == "blackhole" ? "Block" : protocol == "dns" ? "DNS" : "Proxy";
        if (partial)
            strategy += " · Domain only, IP rules may change this result";
        return { {}, action, outbound.value("tag").toString(protocol), label, strategy };
    }

    Result TestProxy(QUrl proxy, const QUrl &url, const Cancel &cancel)
    {
        if (proxy.host().isEmpty() || proxy.port() <= 0)
            return { -1, "No HTTP or SOCKS inbound" };
        if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https"))
            return { -1, "Invalid RealPing URL" };
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
        if (!handle)
            return { -1, "Cannot initialize HTTP client" };
        components::latency::realping::ConfigureRequest(handle.get(), proxy, url);
        curl_easy_setopt(handle.get(), CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle.get(), CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(handle.get(), CURLOPT_XFERINFODATA, cancel.get());
        curl_easy_setopt(handle.get(), CURLOPT_XFERINFOFUNCTION, +[](void *p, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
            return static_cast<std::atomic_bool *>(p)->load();
        });
        long ms = -1;
        const auto error = components::latency::realping::ReadResponse(handle.get(), curl_easy_perform(handle.get()), ms);
        return { static_cast<int>(ms), error };
    }

    Result TestNode(const kernel::KernelPaths &paths, const QJsonObject &profile, const QUrl &url, const Cancel &cancel)
    {
        const auto outbounds = profile.value("outbounds").toArray();
        if (outbounds.isEmpty())
            return { -1, "No outbound" };
        ProbeCore core;
        const auto password = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QJsonObject account{ { "user", "probe" }, { "pass", password } };
        QJsonObject inbound{ { "protocol", "http" }, { "listen", "127.0.0.1" }, { "port", core.port() },
                             { "settings", QJsonObject{ { "accounts", QJsonArray{ account } } } } };
        // The first outbound is the candidate. No bypass rules can silently turn
        // this into a direct measurement. Keep its forward proxy if configured.
        QJsonObject config{ { "inbounds", QJsonArray{ inbound } }, { "outbounds", outbounds } };
        // Preserve the effective resolver without importing user listeners or routing.
        for (const auto key : { "dns", "fakedns", "fakeDns" })
            if (profile.contains(key))
                config.insert(key, profile.value(key));
        QUrl proxy(QString("http://127.0.0.1:%1").arg(core.port()));
        proxy.setUserName("probe");
        proxy.setPassword(password);
        if (const auto error = core.start(paths, config, cancel); !error.isEmpty())
            return { -1, error };
        return TestProxy(proxy, url, cancel);
    }
}
