#include "base/Hysteria2Config.hpp"
#include <catch2/catch_test_macros.hpp>

#include <QJsonArray>

namespace Hysteria2 = Qv2ray::base::hysteria2;

TEST_CASE("Hysteria2 share links produce Xray client settings and round-trip reserved characters")
{
    QString name;
    QString error;
    const auto pin = QString(64, QLatin1Char('a'));
    const auto link = "hy2://user:p%40ss%25%2F%3F%2B@[2001:db8::1]:443,5000-5010/"
                      "?sni=server.example&obfs=salamander&obfs-password=x%25%2B%26&insecure=1&pinSHA256=" +
                      pin + "#Test%20Node";
    const auto outbound = Hysteria2::ParseShareLink(link, &name, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(name == "Test Node");
    REQUIRE(outbound.value("protocol") == "hysteria");

    const auto settings = outbound.value("settings").toObject();
    const auto stream = outbound.value("streamSettings").toObject();
    const auto profile = Hysteria2::ReadProfile(settings, stream);
    REQUIRE(settings.value("version") == 2);
    REQUIRE(stream.value("network") == "hysteria");
    REQUIRE(stream.value("security") == "tls");
    REQUIRE_FALSE(stream.value("tlsSettings").toObject().contains("allowInsecure"));
    REQUIRE(profile.host == "2001:db8::1");
    REQUIRE(profile.port == 443);
    REQUIRE(profile.hopPorts == "443,5000-5010");
    REQUIRE(profile.auth == "user:p@ss%/?+");
    REQUIRE(profile.serverName == "server.example");
    REQUIRE(profile.salamanderPassword == "x%+&");

    const auto exported = Hysteria2::SerializeShareLink(name, settings, stream);
    REQUIRE(exported.startsWith("hysteria2://"));
    REQUIRE(Hysteria2::ParseShareLink(exported, &name, &error) == outbound);
    REQUIRE(error.isEmpty());
}

TEST_CASE("Hysteria2 import defaults to TLS verification and refuses unsupported security options")
{
    QString name = "Fallback";
    QString error;
    const auto outbound = Hysteria2::ParseShareLink("hysteria2://server.example/", &name, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(name == "Fallback");
    REQUIRE(outbound.value("settings").toObject().value("port") == 443);
    REQUIRE(outbound.value("streamSettings").toObject().value("security") == "tls");

    for (const auto &link : { "hy2://server.example?insecure=1", "hy2://server.example?pinSHA256=bad",
                              "hy2://server.example?obfs=salamander", "hy2://server.example?ech=unsupported",
                              "hy2://server.example?sni=one&sni=two", "hy2://server.example:6000-5000",
                              "hy2://server.example:65536" })
    {
        CAPTURE(link);
        REQUIRE(Hysteria2::ParseShareLink(QString::fromLatin1(link), &name, &error).isEmpty());
        REQUIRE_FALSE(error.isEmpty());
    }

    const auto pinned = Hysteria2::ParseShareLink("hy2://server.example?pinSHA256=" + QString(64, QLatin1Char('a')), &name, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(pinned.value("streamSettings").toObject().value("tlsSettings").toObject().value("serverName") == "server.example");
}

TEST_CASE("Changing Hysteria2 credentials and obfuscation preserves advanced TLS and QUIC settings")
{
    const QJsonObject settings{ { "version", 2 }, { "address", "server.example" }, { "port", 443 } };
    QJsonObject stream{
        { "network", "hysteria" },
        { "security", "tls" },
        { "tlsSettings", QJsonObject{ { "serverName", "server.example" }, { "verifyPeerCertByName", "server.example" } } },
        { "hysteriaSettings", QJsonObject{ { "version", 2 }, { "auth", "old" }, { "udpIdleTimeout", 75 } } },
        { "finalmask", QJsonObject{ { "quicParams", QJsonObject{ { "congestion", "bbr" } } },
                                    { "udp", QJsonArray{ QJsonObject{ { "type", "salamander" },
                                                                     { "settings", QJsonObject{ { "password", "old-mask" } } } },
                                                         QJsonObject{ { "type", "udphop" },
                                                                      { "settings", QJsonObject{ { "mode", "intervalRemote" },
                                                                                                 { "remotePorts", "443,5000-5010" },
                                                                                                 { "interval", 50 } } } } } } } }
    };

    auto profile = Hysteria2::ReadProfile(settings, stream);
    REQUIRE(Hysteria2::BuildStream(profile, stream) == stream);
    profile.auth = "new";
    profile.salamanderPassword.clear();
    const auto edited = Hysteria2::BuildStream(profile, stream);
    REQUIRE(edited.value("tlsSettings") == stream.value("tlsSettings"));
    const auto transport = edited.value("hysteriaSettings").toObject();
    REQUIRE(transport.value("auth") == "new");
    REQUIRE(transport.value("udpIdleTimeout") == 75);
    const auto finalMask = edited.value("finalmask").toObject();
    REQUIRE(finalMask.value("quicParams") == stream.value("finalmask").toObject().value("quicParams"));
    REQUIRE(finalMask.value("udp").toArray().size() == 1);
    REQUIRE(finalMask.value("udp").toArray().first() == stream.value("finalmask").toObject().value("udp").toArray().last());
    REQUIRE_FALSE(Hysteria2::SerializeShareLink("Advanced", settings, edited).startsWith("hysteria2://"));
}

TEST_CASE("Hysteria2 panel links preserve independent ports and negotiated bandwidth")
{
    QString name, error;
    const auto parsed = Hysteria2::ParseShareLink(
        "hysteria2://secret@hy.example:443?mport=30000-40000&upmbps=50.5&downmbps=100Mbps&peer=hy.example&insecure=0&sni=hy.example&alpn=h3#Mack-a",
        &name, &error);
    REQUIRE(error.isEmpty());
    REQUIRE(name == "Mack-a");
    const auto settings = parsed.value("settings").toObject();
    const auto stream = parsed.value("streamSettings").toObject();
    const auto mask = stream.value("finalmask").toObject();
    const auto hop = mask.value("udp").toArray().first().toObject().value("settings").toObject();
    REQUIRE(settings.value("port") == 443);
    REQUIRE(hop.value("remotePorts") == "30000-40000");
    REQUIRE(hop.value("mode") == "intervalLocal,intervalRemote");
    REQUIRE_FALSE(hop.contains("interval"));
    REQUIRE(mask.value("quicParams").toObject() == QJsonObject{ { "brutalUp", "50.5 mbps" }, { "brutalDown", "100 mbps" } });
    const auto link = Hysteria2::SerializeShareLink(name, settings, stream);
    REQUIRE(link.contains("mport="));
    REQUIRE(Hysteria2::ParseShareLink(link, &name, &error) == parsed);

    const auto automatic = Hysteria2::ParseShareLink("hy2://example.org?peer=cert.example&upmbps=0&downmbps=0.0", &name, &error);
    const auto automaticStream = automatic.value("streamSettings").toObject();
    REQUIRE(automaticStream.value("tlsSettings").toObject().value("serverName") == "cert.example");
    REQUIRE_FALSE(automaticStream.contains("finalmask"));
}

TEST_CASE("Hysteria2 Gecko, ECH and randomized hops survive a share round trip")
{
    QString name, error;
    const auto parsed = Hysteria2::ParseShareLink(
        "hy2://pass@example.org?mports=5000:5010,6000&hop_interval=10s&hop_interval_max=30s&bbr_profile=conservative"
        "&obfs=gecko&obfs-password=test&min_packet_size=600&max_packet_size=1250"
        "&ech=AF7%2BDQBaAAAgACCwxEe1CTaMZZDCTL7mBbzoYbo1ibGC6LU0Ax/ABtdkNwAkAAEAAQABAAIAAQADAAIAAQACAAIAAgADAAMAAQADAAIAAwADAAtleGFtcGxlLm9yZwAA",
        &name, &error);
    REQUIRE(error.isEmpty());
    const auto settings = parsed.value("settings").toObject();
    const auto stream = parsed.value("streamSettings").toObject();
    const auto profile = Hysteria2::ReadProfile(settings, stream);
    REQUIRE(profile.hopInterval == "10-30");
    REQUIRE(profile.hopPorts == "5000-5010,6000");
    REQUIRE(profile.geckoSize == "600-1250");
    REQUIRE(profile.ech.startsWith("AF7+"));
    const auto masks = stream.value("finalmask").toObject().value("udp").toArray();
    REQUIRE(masks.first().toObject().value("type") == "salamander");
    REQUIRE(masks.last().toObject().value("type") == "udphop");
    const auto link = Hysteria2::SerializeShareLink(name, settings, stream);
    REQUIRE(Hysteria2::ParseShareLink(link, &name, &error) == parsed);
}

TEST_CASE("Hysteria2 rejects conflicting aliases and invalid transport parameters")
{
    QString name, error;
    for (const auto &part : { "?mport=5000&mports=5001", "?peer=a&sni=b", ":443-445?mport=5000", "?hop_interval=30", "?mport=1234&hop_interval=4",
                              "?mport=1234&hop_interval=50&hop_interval_max=20", "?obfs=gecko&obfs-password=x&maxPacketSize=2049",
                              "?minPacketSize=12", "?upmbps=0.4", "?downmbps=-10", "?upmbps=1e2", "?bbr_profile=bad", "?ech=https://example.org" })
    {
        CAPTURE(part);
        REQUIRE(Hysteria2::ParseShareLink(QStringLiteral("hy2://example.org") + part, &name, &error).isEmpty());
        REQUIRE_FALSE(error.isEmpty());
    }
}

TEST_CASE("Hysteria2 advanced QUIC edits preserve Xray units, opaque keys and non-port masks")
{
    const QJsonObject settings{ { "version", 2 }, { "address", "example.org" }, { "port", 443 } };
    auto stream = Hysteria2::BuildStream(Hysteria2::ReadProfile(settings, {}));
    const QJsonObject quic{ { "brutalUp", "1 gbps" }, { "brutalDown", "512 kbps" }, { "maxStreamReceiveWindow", 8388608 } };
    const QJsonArray masks{ QJsonObject{ { "type", "udphop" }, { "settings", QJsonObject{ { "mode", "intervalLocal" }, { "interval", 30 } } } } };
    stream["finalmask"] = QJsonObject{ { "quicParams", quic }, { "udp", masks } };
    auto profile = Hysteria2::ReadProfile(settings, stream);
    REQUIRE(profile.upMbps == "1024");
    REQUIRE(profile.downMbps == "0.5");
    profile.congestion = "force-brutal";
    profile.idleTimeout = 20;
    profile.keepAlive = 5;
    profile.disableGso = true;
    profile.disableMtuDiscovery = true;
    REQUIRE(Hysteria2::ValidationError(profile).isEmpty());
    const auto edited = Hysteria2::BuildStream(profile, stream);
    const auto finalMask = edited.value("finalmask").toObject();
    REQUIRE(finalMask.value("udp") == masks);
    const auto params = finalMask.value("quicParams").toObject();
    REQUIRE(params.value("brutalUp") == "1 gbps");
    REQUIRE(params.value("maxStreamReceiveWindow") == 8388608);
    REQUIRE(params.value("maxIdleTimeout") == 20);
    REQUIRE(params.value("keepAlivePeriod") == 5);
    REQUIRE(params.value("disableGSO") == true);
    REQUIRE(params.value("disablePathMTUDiscovery") == true);
    REQUIRE_FALSE(Hysteria2::SerializeShareLink("Advanced", settings, edited).startsWith("hysteria2://"));
    profile.upMbps.clear();
    REQUIRE_FALSE(Hysteria2::ValidationError(profile).isEmpty());
}
