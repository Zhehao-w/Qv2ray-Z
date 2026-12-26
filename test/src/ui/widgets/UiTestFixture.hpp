#pragma once

#include "components/plugins/QvPluginHost.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include "core/handler/ConfigHandler.hpp"
#include "core/connection/Generation.hpp"
#include "core/handler/KernelInstanceHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "ui/widgets/Qv2rayWidgetApplication.hpp"
#include "ui/widgets/widgets/DnsSettingsWidget.hpp"
#include "ui/widgets/windows/w_MainWindow.hpp"
#include "core/connection/Serialization.hpp"
#include "ui/widgets/windows/w_PreferencesWindow.hpp"
#include "utils/QvHelpers.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest/QTest>

namespace UiTest
{
    class RoutingTestApplication : public Qv2rayWidgetApplication
    {
      public:
        using Qv2rayWidgetApplication::Qv2rayWidgetApplication;
        int subscriptionPrompts = 0;
        int warnings = 0;
        QString warning;
        bool modalWarnings = false;
        MessageOpt answer = Yes;
        void MessageBoxWarn(QWidget *parent, const QString &title, const QString &text) override
        {
            ++warnings;
            warning = text;
            if (modalWarnings)
            {
                QTimer::singleShot(0,
                                   []
                                   {
                                       for (auto *widget : QApplication::topLevelWidgets())
                                           if (auto *box = qobject_cast<QMessageBox *>(widget))
                                               box->accept();
                                   });
                Qv2rayWidgetApplication::MessageBoxWarn(parent, title, text);
            }
        }
        MessageOpt MessageBoxAsk(QWidget *, const QString &title, const QString &, const QList<MessageOpt> &) override
        {
            if (title == "Update Subscriptions")
                ++subscriptionPrompts;
            return answer;
        }
    };

    inline RoutingTestApplication *application;

    struct Fixture
    {
        QTemporaryDir directory;
        explicit Fixture(const QByteArray &routes = {}, bool directoryInsteadOfFile = false)
        {
            REQUIRE(directory.isValid());
            delete application->ConfigObject;
            application->ConfigObject = new Qv2rayConfigObject;
            GlobalConfig.uiConfig.quietMode = true;
            GlobalConfig.kernelConfig.enableAPI = false;
            GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy = false;
            application->StartupArguments = {};
            application->ConfigPath = directory.path() + "/";
            application->warnings = 0;
            application->warning.clear();
            application->modalWarnings = false;
            application->answer = Yes;
            if (directoryInsteadOfFile)
                REQUIRE(QDir().mkpath(application->ConfigPath + "routes.json"));
            else if (!routes.isEmpty())
                REQUIRE(StringToFile(QString::fromUtf8(routes), application->ConfigPath + "routes.json"));
            PluginHost = new QvPluginHost;
            RouteManager = new RouteHandler;
            ConnectionManager = new QvConfigHandler;
        }
        void ValidateRuntime(const CONFIGROOT &root) const
        {
            const auto binary = qEnvironmentVariable("XRAY_BIN");
            GlobalConfig.kernelConfig.KernelPath(binary);
            GlobalConfig.kernelConfig.AssetsPath(qEnvironmentVariable("GEO_DIR", QFileInfo(binary).absolutePath()));
            const auto path = directory.filePath("runtime.json");
            REQUIRE(StringToFile(JsonToString(root), path));
            const auto error = V2RayKernelInstance::ValidateConfig(path);
            INFO(error.value_or("").toStdString());
            REQUIRE_FALSE(error);
        }
        ~Fixture()
        {
            delete ConnectionManager;
            ConnectionManager = nullptr;
            KernelInstance = nullptr;
            delete RouteManager;
            RouteManager = nullptr;
            delete PluginHost;
            PluginHost = nullptr;
            application->processEvents();
        }
    };

    inline CONFIGROOT ComplexRoot()
    {
        return CONFIGROOT(QJsonObject{
            { "outbounds", QJsonArray{ QJsonObject{ { "protocol", "freedom" }, { "tag", "direct" } } } },
            { "routing",
              QJsonObject{
                  { "rules", QJsonArray{ QJsonObject{ { "type", "field" }, { "ip", QJsonArray{ "0.0.0.0/0" } }, { "outboundTag", "direct" } } } } } },
            { "dns",
              QJsonObject{ { "hosts", QJsonObject{ { "array.example", QJsonArray{ "1.1.1.1", "8.8.8.8" } }, { "string.example", "127.0.0.1" } } },
                           { "servers", QJsonArray{ QJsonObject{ { "address", "1.1.1.1" },
                                                                 { "domains", QJsonArray{ "domain:one.example" } },
                                                                 { "skipFallback", true },
                                                                 { "futureServer", "first" } },
                                                    QJsonObject{ { "address", "1.1.1.1" },
                                                                 { "domains", QJsonArray{ "domain:two.example" } },
                                                                 { "futureServer", "second" } },
                                                    "8.8.8.8" } },
                           { "disableFallbackIfMatch", true },
                           { "futureDns", QJsonObject{ { "keep", true } } } } },
            { "observatory", QJsonObject{ { "subjectSelector", QJsonArray{ "direct" } },
                                          { "probeURL", "https://probe.example/" },
                                          { "probeInterval", "1m" },
                                          { "enableConcurrency", true } } },
            { "browserForwarder", QJsonObject{ { "listenAddr", "127.0.0.1" }, { "listenPort", 12345 }, { "future", true } } },
            { "fakedns", QJsonArray{ QJsonObject{ { "ipPool", "198.18.0.0/15" }, { "poolSize", 65535 } } } },
            { "futureRoot", true } });
    }

    template<typename T>
    T *Child(QObject &object, const char *name)
    {
        auto *widget = object.findChild<T *>(name);
        REQUIRE(widget);
        return widget;
    }

    inline void EditLine(QLineEdit *line, const QString &text)
    {
        line->setText(text);
        REQUIRE(QMetaObject::invokeMethod(line, "textEdited", Qt::DirectConnection, Q_ARG(QString, text)));
    }
} // namespace
