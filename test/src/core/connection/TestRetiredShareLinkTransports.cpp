#include "Common.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "core/connection/Generation.hpp"
#include "core/connection/OutboundEditorPersistence.hpp"
#include "core/connection/Serialization.hpp"
#include "core/settings/SettingsBackend.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <QJsonDocument>
#include <QTemporaryDir>
#include <QScopedValueRollback>

namespace
{
    const QString Id = QStringLiteral("b0dd64e4-0fbd-4038-9139-d1f32a68a0dc");

    QString Base64VMess(const QString &network, const QString &header, bool hasSeed)
    {
        QJsonObject settings{ { "v", 2 }, { "ps", "Legacy" }, { "add", "example.com" }, { "port", 443 },
                              { "id", Id }, { "net", network }, { "type", header } };
        if (hasSeed)
            settings["seed"] = "";
        return "vmess://" + QString::fromLatin1(QJsonDocument(settings).toJson(QJsonDocument::Compact).toBase64());
    }

    CONFIGROOT MakeConfig(const QString &protocol, const QJsonObject &stream)
    {
        const QJsonObject user{ { "id", Id }, { "encryption", "none" } };
        const QJsonObject server{ { "address", "example.com" }, { "port", 443 }, { "users", QJsonArray{ user } } };
        const auto outbound = GenerateOutboundEntry("proxy", protocol, OUTBOUNDSETTING(QJsonObject{ { "vnext", QJsonArray{ server } } }), stream);
        return CONFIGROOT(QJsonObject{ { "outbounds", QJsonArray{ outbound } } });
    }
}

TEST_CASE("Retired transports and mKCP fields are rejected at the share-link boundary")
{
    using Case = std::pair<const char *, bool>;
    const auto entry = GENERATE(Case{ "quic", false }, Case{ "http", false }, Case{ "h2", false },
                                Case{ "h3", false }, Case{ "kcp", false }, Case{ "kcp", true });
    const auto network = QString::fromLatin1(entry.first);
    const auto hasSeed = entry.second;
    const bool kcp = network == "kcp";
    // Modern and Base64 VMess use type for the old mKCP header. VLESS uses headerType.
    const QString header = kcp && !hasSeed ? "dtls" : "none";
    const QString seed = hasSeed ? "&seed=" : "";

    QvTestApplication app;
    QTemporaryDir profile;
    REQUIRE(profile.isValid());
    SetConfigDirPath(profile.path());
    QvPluginHost host;
    QScopedValueRollback<QvPluginHost *> activeHost(PluginHost, &host);

    const QString vless = "vless://" + Id + "@example.com:443?type=" + network + "&headerType=" + header + seed + "#Legacy";
    const QString modern = "vmess://" + network + ":" + Id + "-0@example.com:443?type=" + header + seed + "#Legacy";
    const QString expectedError = kcp ? (hasSeed ? "mKCP seed" : "mKCP header") : "transport: " + network;
    for (const auto &link : { vless, modern, Base64VMess(network, header, hasSeed) })
    {
        QString alias;
        QString error;
        CAPTURE(link, expectedError);
        REQUIRE(ConvertConfigFromString(link, &alias, &error).isEmpty());
        REQUIRE(error.contains(expectedError));
    }

    QJsonObject stream{ { "network", network } };
    if (kcp)
        stream["kcpSettings"] = QJsonObject{ { "seed", hasSeed ? "old" : "" }, { "header", QJsonObject{ { "type", header } } } };
    const bool previousFormat = GlobalConfig.uiConfig.useOldShareLinkFormat;
    for (const auto &protocol : { QStringLiteral("vless"), QStringLiteral("vmess") })
    {
        const auto config = MakeConfig(protocol, stream);
        const auto expected = QStringLiteral("(Unsupported %1 %2)").arg(protocol == "vless" ? "VLESS" : "VMess",
                                                                        kcp ? "mKCP header/seed" : "transport");
        for (const auto oldFormat : { false, true })
        {
            GlobalConfig.uiConfig.useOldShareLinkFormat = oldFormat;
            const auto link = ConvertConfigToString("Legacy", "test", config, false);
            GlobalConfig.uiConfig.useOldShareLinkFormat = previousFormat;
            CHECK(link == expected);
        }
    }
}

TEST_CASE("mKCP remains usable without retired header and seed settings")
{
    QvTestApplication app;
    for (const auto &link : { "vless://" + Id + "@example.com:443?type=kcp&headerType=none",
                              "vmess://kcp:" + Id + "-0@example.com:443?type=none",
                              Base64VMess("kcp", "none", false) })
    {
        QString alias;
        QString error;
        REQUIRE_FALSE(ConvertConfigFromString(link, &alias, &error).isEmpty());
        REQUIRE(error.isEmpty());
    }
}

TEST_CASE("Legacy QUIC settings remain model round-trip compatible")
{
    const QJsonObject original{
        { "network", "quic" },
        { "quicSettings", QJsonObject{ { "security", "none" }, { "key", "legacy-key" }, { "header", QJsonObject{ { "type", "none" } } } } }
    };

    const auto typed = StreamSettingsObject::fromJson(original);
    const auto roundTripped = typed.toJson();
    const auto reparsed = StreamSettingsObject::fromJson(roundTripped);

    REQUIRE(typed.network == "quic");
    REQUIRE(typed.quicSettings.security == "none");
    REQUIRE(typed.quicSettings.key == "legacy-key");
    REQUIRE(typed.quicSettings.header.type == "none");
    REQUIRE(roundTripped["network"] == "quic");
    REQUIRE(roundTripped["quicSettings"].toObject()["key"] == "legacy-key");
    REQUIRE(reparsed.network == "quic");
    REQUIRE(reparsed.quicSettings.security == "none");
    REQUIRE(reparsed.quicSettings.key == "legacy-key");
    REQUIRE(reparsed.quicSettings.header.type == "none");
}

TEST_CASE("Legacy HTTP settings remain model round-trip compatible")
{
    const QJsonObject original{
        { "network", "http" },
        { "httpSettings",
          QJsonObject{ { "host", QJsonArray{ " legacy.example.com ", "alt.example.com" } },
                       { "path", "/legacy" },
                       { "method", "GET" },
                       { "headers", QJsonObject{ { "X-Test", QJsonArray{ "one", "two" } } } } } }
    };

    const auto typed = StreamSettingsObject::fromJson(original);
    const auto roundTripped = typed.toJson();
    const auto reparsed = StreamSettingsObject::fromJson(roundTripped);
    const QList<QString> expectedHosts{ " legacy.example.com ", "alt.example.com" };

    REQUIRE(typed.network == "http");
    REQUIRE(typed.httpSettings.host == expectedHosts);
    REQUIRE(typed.httpSettings.path == "/legacy");
    REQUIRE(typed.httpSettings.method == "GET");
    REQUIRE(roundTripped["network"] == "http");
    REQUIRE(reparsed.network == "http");
    REQUIRE(reparsed.httpSettings.host == typed.httpSettings.host);
    REQUIRE(reparsed.httpSettings.path == typed.httpSettings.path);
    REQUIRE(reparsed.httpSettings.method == typed.httpSettings.method);
    REQUIRE(reparsed.httpSettings.headers == typed.httpSettings.headers);
}

TEST_CASE("Runtime filtering strips removed mKCP fields without touching active settings or FinalMask")
{
    CONFIGROOT root;
    QJsonObject kcpOutbound{
        { "protocol", "vless" },
        { "streamSettings",
          QJsonObject{ { "network", "kcp" },
                       { "kcpSettings",
                         QJsonObject{ { "mtu", 1400 },
                                      { "tti", 50 },
                                      { "seed", "legacy-seed" },
                                      { "header", QJsonObject{ { "type", "srtp" } } },
                                      { "futureKcpField", 7 } } },
                       { "finalmask", QJsonObject{ { "udp", QJsonObject{ { "mode", "keep" } } } } } } }
    };
    QJsonObject tcpOutbound{
        { "protocol", "vless" },
        { "streamSettings",
          QJsonObject{ { "network", "tcp" },
                       { "kcpSettings",
                         QJsonObject{ { "mtu", 1250 },
                                      { "seed", "dormant" },
                                      { "header", QJsonObject{ { "type", "srtp" } } },
                                      { "futureDormantKcpField", "keep" } } } } }
    };
    QJsonObject kcpInbound{
        { "protocol", "dokodemo-door" },
        { "streamSettings",
          QJsonObject{ { "network", "kcp" },
                       { "kcpSettings",
                         QJsonObject{ { "mtu", 1300 },
                                      { "seed", "legacy-inbound-seed" },
                                      { "header", QJsonObject{ { "type", "dtls" } } },
                                      { "futureInboundKcpField", "keep" } } } } }
    };
    root["outbounds"] = QJsonArray{ kcpOutbound, tcpOutbound };
    root["inbounds"] = QJsonArray{ kcpInbound };

    FillupTagsFilter(root, "outbounds");
    FillupTagsFilter(root, "inbounds");

    const auto activeStream = root["outbounds"].toArray().at(0).toObject()["streamSettings"].toObject();
    const auto activeKcp = activeStream["kcpSettings"].toObject();
    REQUIRE_FALSE(activeKcp.contains("header"));
    REQUIRE_FALSE(activeKcp.contains("seed"));
    REQUIRE(activeKcp["mtu"] == 1400);
    REQUIRE(activeKcp["tti"] == 50);
    REQUIRE(activeKcp["futureKcpField"] == 7);
    REQUIRE(activeStream["finalmask"].toObject()["udp"].toObject()["mode"] == "keep");

    const auto dormantKcp = root["outbounds"].toArray().at(1).toObject()["streamSettings"].toObject()["kcpSettings"].toObject();
    REQUIRE_FALSE(dormantKcp.contains("header"));
    REQUIRE_FALSE(dormantKcp.contains("seed"));
    REQUIRE(dormantKcp["mtu"] == 1250);
    REQUIRE(dormantKcp["futureDormantKcpField"] == "keep");

    const auto inboundKcp = root["inbounds"].toArray().at(0).toObject()["streamSettings"].toObject()["kcpSettings"].toObject();
    REQUIRE_FALSE(inboundKcp.contains("header"));
    REQUIRE_FALSE(inboundKcp.contains("seed"));
    REQUIRE(inboundKcp["mtu"] == 1300);
    REQUIRE(inboundKcp["futureInboundKcpField"] == "keep");
}

TEST_CASE("Legacy mKCP header and seed remain persisted-config compatible through editor round trip")
{
    OUTBOUND original;
    original["protocol"] = "vless";
    const QJsonObject originalStream{
        { "network", "kcp" },
        { "kcpSettings",
          QJsonObject{ { "mtu", 1350 },
                       { "seed", "legacy-seed" },
                       { "header", QJsonObject{ { "type", "srtp" }, { "futureHeaderField", 9 } } },
                       { "futureKcpField", "keep" } } }
    };
    original["streamSettings"] = originalStream;

    auto typed = StreamSettingsObject::fromJson(originalStream);
    typed.kcpSettings.mtu = 1400;
    auto edited = GenerateOutboundEntry("proxy", "vless", OUTBOUNDSETTING{}, typed.toJson());
    const auto resultStream = PreserveUneditedOutboundFields(original, edited)["streamSettings"].toObject();
    const auto resultKcp = resultStream["kcpSettings"].toObject();

    REQUIRE(resultKcp["mtu"] == 1400);
    REQUIRE(resultKcp["seed"] == "legacy-seed");
    REQUIRE(resultKcp["header"].toObject()["type"] == "srtp");
    REQUIRE(resultKcp["header"].toObject()["futureHeaderField"] == 9);
    REQUIRE(resultKcp["futureKcpField"] == "keep");
}
