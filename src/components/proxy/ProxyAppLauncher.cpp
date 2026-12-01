#include "ProxyAppLauncher.hpp"

#include "core/handler/KernelInstanceHandler.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <tlhelp32.h>

#include <array>
#endif

namespace Qv2ray::components::proxy::apps
{
    namespace
    {
        bool IsRunning(const QFileInfo &file)
        {
#ifdef Q_OS_WIN
            const auto path = file.canonicalFilePath();
            if (path.isEmpty())
                return false;
            const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snapshot == INVALID_HANDLE_VALUE)
                return false;

            std::array<wchar_t, 32768> imagePath;
            PROCESSENTRY32W entry{};
            entry.dwSize = sizeof(entry);
            bool found = false;
            for (auto ok = Process32FirstW(snapshot, &entry); ok && !found; ok = Process32NextW(snapshot, &entry))
            {
                if (file.fileName().compare(QString::fromWCharArray(entry.szExeFile), Qt::CaseInsensitive) != 0)
                    continue;
                const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
                if (!process)
                    continue;
                auto size = static_cast<DWORD>(imagePath.size());
                if (QueryFullProcessImageNameW(process, 0, imagePath.data(), &size))
                {
                    const QFileInfo image(QDir::fromNativeSeparators(QString::fromWCharArray(imagePath.data(), static_cast<int>(size))));
                    found = path.compare(image.canonicalFilePath(), Qt::CaseInsensitive) == 0;
                }
                CloseHandle(process);
            }
            CloseHandle(snapshot);
            return found;
#else
            Q_UNUSED(file)
            return false;
#endif
        }
    } // namespace

    QProcessEnvironment ProxyEnvironment(QProcessEnvironment environment, const QUrl &proxyUrl)
    {
        const auto url = QString::fromLatin1(proxyUrl.toEncoded());
        environment.insert("HTTP_PROXY", url);
        environment.insert("HTTPS_PROXY", url);
        // Keep existing bypasses, and keep the app's own local services reachable.
        auto bypasses = environment.value("NO_PROXY").split(QLatin1Char(','));
        bypasses.removeAll(QString());
        for (const auto &host : { QStringLiteral("localhost"), QStringLiteral("127.0.0.1"), QStringLiteral("::1") })
        {
            if (!bypasses.contains(host, Qt::CaseInsensitive))
                bypasses.append(host);
        }
        environment.insert("NO_PROXY", bypasses.join(QLatin1Char(',')));
        return environment;
    }

    QString UnavailableReason()
    {
        using core::handler::KernelInstance;
        if (!KernelInstance || !KernelInstance->IsKernelRunning() || KernelInstance->CurrentConnection().isEmpty())
            return QCoreApplication::translate("ProxyAppLauncher", "Connect to a server to launch apps through the proxy.");
        if (KernelInstance->CurrentHttpProxyUrl().isEmpty())
            return QCoreApplication::translate("ProxyAppLauncher",
                                               "The active connection has no usable HTTP inbound. Check Preferences → Inbound Settings.");
        return {};
    }

    QString Launch(const QString &executable)
    {
        if (const auto reason = UnavailableReason(); !reason.isEmpty())
            return reason;

        const QFileInfo file(executable);
        if (!file.isAbsolute() || !file.isFile() || file.suffix().compare(QLatin1String("exe"), Qt::CaseInsensitive) != 0)
            return QCoreApplication::translate("ProxyAppLauncher",
                                               "The executable could not be found. Remove the saved entry and add the executable again.");
        if (IsRunning(file))
            return QCoreApplication::translate("ProxyAppLauncher",
                                               "This app is already running. Exit it completely before launching it through the proxy.");

        QProcess process;
        process.setProgram(file.absoluteFilePath());
        process.setWorkingDirectory(file.absolutePath());
        const auto &proxyUrl = core::handler::KernelInstance->CurrentHttpProxyUrl();
        process.setProcessEnvironment(ProxyEnvironment(QProcessEnvironment::systemEnvironment(), proxyUrl));
        if (!process.startDetached())
            return QCoreApplication::translate("ProxyAppLauncher", "Could not launch the app. %1").arg(process.errorString());
        return {};
    }
} // namespace Qv2ray::components::proxy::apps
