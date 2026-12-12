#include "src/core/kernel/KernelProcessLifecycle.hpp"
#include "core/handler/KernelInstanceHandler.hpp"
#include "utils/QvHelpers.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QThread>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

#include "CatchRunner.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

namespace
{
    QString fixtureExecutable;

    class TestApplication final : public Qv2ray::Qv2rayApplicationInterface
    {
        void MessageBoxWarn(QWidget *, const QString &, const QString &) override {}
        void MessageBoxInfo(QWidget *, const QString &, const QString &) override {}
        Qv2ray::MessageOpt MessageBoxAsk(QWidget *, const QString &, const QString &, const QList<Qv2ray::MessageOpt> &) override
        {
            return Qv2ray::No;
        }
        void OpenURL(const QString &) override {}
    };

    class ScopedEnvironment
    {
      public:
        ScopedEnvironment(const char *name, const QByteArray &value) : name(name), wasSet(qEnvironmentVariableIsSet(name)), previous(qgetenv(name))
        {
            qputenv(name, value);
        }

        ~ScopedEnvironment()
        {
            if (wasSet)
                qputenv(name.constData(), previous);
            else
                qunsetenv(name.constData());
        }

      private:
        QByteArray name;
        bool wasSet;
        QByteArray previous;
    };
} // namespace

int main(int argc, char *argv[])
{
    const auto fixtureMode = qgetenv("QV2RAY_PROCESS_FIXTURE_MODE");
    if (!fixtureMode.isEmpty())
    {
        if (fixtureMode == "xray")
        {
            QCoreApplication app(argc, argv);
            const auto arguments = app.arguments();
            if (arguments.contains("version"))
            {
                std::puts("Xray test fixture");
                return 0;
            }
            const auto config = JsonFromString(StringFromFile(arguments.last()));
            if (arguments.contains("-test"))
                return config.value("failValidation").toBool() ? 1 : 0;
            if (config.value("failStartup").toBool())
                return 7;
            QThread::sleep(30);
            return 0;
        }
        if (fixtureMode == "short")
        {
            QThread::msleep(100);
            return 0;
        }
        if (fixtureMode == "early-exit")
        {
            QThread::msleep(100);
            return 7;
        }
        if (fixtureMode == "sleep")
        {
            QThread::sleep(30);
            return 0;
        }
        if (fixtureMode == "stderr-sleep")
        {
            std::fputs("fixture stderr\n", stderr);
            std::fflush(stderr);
            QThread::sleep(30);
            return 0;
        }
        return 9;
    }

    QCoreApplication app(argc, argv);
    fixtureExecutable = QCoreApplication::applicationFilePath();
    return RunCatchTests(argc, argv);
}

TEST_CASE("Kernel process lifecycle is bounded")
{
    using namespace Qv2ray::core::kernel;

    SECTION("missing executable is rejected without leaving a process behind")
    {
        QProcess process;
        process.setProgram(QDir(QDir::tempPath()).filePath("qv2ray-z-definitely-missing-kernel"));
        process.start();

        QString error;
        REQUIRE_FALSE(StartProcessBounded(process, 250, &error));
        REQUIRE(process.state() == QProcess::NotRunning);
        REQUIRE_FALSE(error.isEmpty());
    }

    SECTION("a child that exits during the startup grace window is rejected")
    {
        ScopedEnvironment environment("QV2RAY_PROCESS_FIXTURE_MODE", "early-exit");
        QProcess process;
        process.setProgram(fixtureExecutable);
        process.start();

        QString error;
        REQUIRE(StartProcessBounded(process, 2000, &error));
        REQUIRE_FALSE(ConfirmProcessStable(process, 500, &error));
        REQUIRE(process.state() == QProcess::NotRunning);
        REQUIRE(error.contains("startup", Qt::CaseInsensitive));
        REQUIRE(error.contains("7"));
    }

    SECTION("startup stability probing does not dispatch unrelated queued events")
    {
        ScopedEnvironment environment("QV2RAY_PROCESS_FIXTURE_MODE", "sleep");
        QProcess process;
        process.setProgram(fixtureExecutable);
        process.start();

        QString error;
        REQUIRE(StartProcessBounded(process, 2000, &error));

        bool queuedEventDelivered = false;
        QTimer::singleShot(0, [&queuedEventDelivered]() { queuedEventDelivered = true; });

        REQUIRE(ConfirmProcessStable(process, 50, &error));
        REQUIRE_FALSE(queuedEventDelivered);

        QCoreApplication::processEvents();
        REQUIRE(queuedEventDelivered);

        REQUIRE(StopProcessBounded(process, 0, 2000, &error) != ProcessStopResult::Failed);
    }

    SECTION("a normally starting child can finish within the bound")
    {
        ScopedEnvironment environment("QV2RAY_PROCESS_FIXTURE_MODE", "short");
        QProcess process;
        process.setProgram(fixtureExecutable);
        process.start();

        QString error;
        REQUIRE(StartProcessBounded(process, 2000, &error));
        REQUIRE(ConfirmProcessStable(process, 25, &error));
        REQUIRE(WaitForProcessFinishedBounded(process, 2000, 1000, &error));
        REQUIRE(process.state() == QProcess::NotRunning);
        REQUIRE(process.exitStatus() == QProcess::NormalExit);
        REQUIRE(process.exitCode() == 0);
    }

    SECTION("finish timeout kills a stuck child and reports the timeout")
    {
        ScopedEnvironment environment("QV2RAY_PROCESS_FIXTURE_MODE", "stderr-sleep");
        QProcess process;
        process.setProgram(fixtureExecutable);
        process.setReadChannel(QProcess::StandardError);
        process.start();

        QString error;
        REQUIRE(StartProcessBounded(process, 2000, &error));
        REQUIRE((process.bytesAvailable() > 0 || process.waitForReadyRead(2000)));
        REQUIRE_FALSE(WaitForProcessFinishedBounded(process, 25, 2000, &error));
        REQUIRE(process.state() == QProcess::NotRunning);
        REQUIRE(error.contains("timed out", Qt::CaseInsensitive));
        REQUIRE(error.contains("fixture stderr", Qt::CaseInsensitive));
    }

    SECTION("stop never waits indefinitely for a long-running child")
    {
        ScopedEnvironment environment("QV2RAY_PROCESS_FIXTURE_MODE", "sleep");
        QProcess process;
        process.setProgram(fixtureExecutable);
        process.start();

        QString error;
        REQUIRE(StartProcessBounded(process, 2000, &error));
        const auto result = StopProcessBounded(process, 0, 2000, &error);
        REQUIRE(result != ProcessStopResult::Failed);
        REQUIRE(process.state() == QProcess::NotRunning);
    }
}

TEST_CASE("A failed core switch keeps or restores the active configuration")
{
    using Qv2ray::core::handler::KernelInstanceHandler;

    const auto failure = GENERATE("failValidation", "failStartup");
    TestApplication app;
    QTemporaryDir profile;
    REQUIRE(profile.isValid());
    app.ConfigPath = profile.path() + "/";
    app.StartupArguments = {};
    GlobalConfig.kernelConfig.KernelPath(fixtureExecutable);
    GlobalConfig.kernelConfig.AssetsPath(profile.path());
    REQUIRE(StringToFile("geo fixture", profile.filePath("geoip.dat")));
    REQUIRE(StringToFile("geo fixture", profile.filePath("geosite.dat")));
    const auto missing = Qv2ray::core::kernel::V2RayKernelInstance::ValidateKernel(fixtureExecutable, profile.path(), true);
    REQUIRE_FALSE(missing.first);
    REQUIRE(missing.second.value_or("").contains("geoip-only-cn-private.dat"));
    ScopedEnvironment environment("QV2RAY_PROCESS_FIXTURE_MODE", "xray");
    int disconnects = 0;
    KernelInstanceHandler handler;
    const ConnectionGroupPair previous{ ConnectionId{ "original" }, GroupId{ "group" } };
    const ConnectionGroupPair next{ ConnectionId{ "candidate" }, GroupId{ "group" } };
    const CONFIGROOT working(QJsonObject{ { "fixture", "working core" } });
    CONFIGROOT invalid = working;
    invalid[failure] = true;
    QObject::connect(&handler, &KernelInstanceHandler::OnDisconnected, &handler, [&disconnects] { ++disconnects; });

    REQUIRE_FALSE(handler.StartConnection(previous, working).has_value());
    REQUIRE(handler.StartConnection(next, invalid).has_value());
    REQUIRE(handler.IsKernelRunning());
    REQUIRE(handler.CurrentConnection() == previous);
    REQUIRE(disconnects == (QString(failure) == "failStartup" ? 1 : 0));
    REQUIRE(JsonFromString(StringFromFile(profile.filePath("generated/config.gen.json"))) == working);
    handler.StopConnection();
}
