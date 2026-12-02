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
