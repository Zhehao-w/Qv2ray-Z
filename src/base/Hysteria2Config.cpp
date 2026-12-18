#include "Hysteria2Config.hpp"

#include "TlsCertificatePin.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>
#include <limits>

namespace Qv2ray::base::hysteria2
{
    namespace
    {
        int FirstPort(const QString &ports)
        {
            static const QRegularExpression portRange(QStringLiteral("^([0-9]{1,5})(?:-([0-9]{1,5}))?$"));
            int first = 0;
            for (const auto &range : ports.split(QLatin1Char(',')))
            {
                const auto match = portRange.match(range);
                const auto start = match.captured(1).toInt();
                const auto end = match.captured(2).isEmpty() ? start : match.captured(2).toInt();
                if (!match.hasMatch() || start == 0 || end < start || end > 65535)
                    return 0;
                if (first == 0)
                    first = start;
            }
            return first;
        }

        void SetOptional(QJsonObject &object, const QString &key, const QString &value)
        {
            if (value.isEmpty())
                object.remove(key);
            else
                object.insert(key, value);
        }

        bool ValidRange(const QString &text, int minimum, int maximum)
        {
            static const QRegularExpression range(QStringLiteral("^([0-9]+)(?:-([0-9]+))?$"));
            const auto match = range.match(text);
            const int first = match.captured(1).toInt();
            const int last = match.captured(2).isEmpty() ? first : match.captured(2).toInt();
            return match.hasMatch() && first >= minimum && last >= first && last <= maximum;
        }

        // A panel reports Mbps, whereas Xray accepts binary multiples and bare bits per second.
        QString Mbps(const QString &input, bool fromXray = false)
        {
            const auto text = input.trimmed();
            static const QRegularExpression speed(QStringLiteral("^([0-9]+(?:[.][0-9]+)?) *([kmgt]?)(?:b(?:ps)?)?$"));
            const auto match = speed.match(text.toLower());
            if (!match.hasMatch())
                return text;
            auto rate = match.captured(1).toDouble();
            if (!fromXray && match.captured(1).size() != text.size() && !text.endsWith("mbps", Qt::CaseInsensitive))
                return text;
            if (rate == 0)
                return {};
            if (!fromXray || match.captured(2) == "m")
                return match.captured(1);
            const int power = match.captured(2).isEmpty() ? 0 : QStringLiteral("kmgt").indexOf(match.captured(2)) + 1;
            return QString::number(std::ldexp(rate, 10 * (power - 2)), 'f', 9).remove(QRegularExpression("0+$")).remove(QRegularExpression("[.]$"));
        }

        // ECHConfigList is a length-prefixed TLS vector of versioned ECHConfig records.
        bool ValidEch(const QString &value)
        {
            const auto bytes = QByteArray::fromBase64(value.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
            const auto length = [&](int i) { return (quint8(bytes[i]) << 8) | quint8(bytes[i + 1]); };
            if (bytes.size() < 6 || length(0) != bytes.size() - 2)
                return false;
            int offset = 2;
            while (offset < bytes.size())
            {
                if (offset + 4 > bytes.size() || !length(offset + 2))
                    return false;
                offset += 4 + length(offset + 2);
            }
            return offset == bytes.size();
        }

        int MaskIndex(const QJsonArray &masks, const QString &type)
        {
            for (int i = 0; i < masks.size(); ++i)
                if (masks.at(i).toObject().value("type") == type)
                    return i;
            return -1;
        }

        QJsonObject MaskSettings(const QJsonArray &masks, const QString &type)
        {
            const int i = MaskIndex(masks, type);
            return i < 0 ? QJsonObject{} : masks.at(i).toObject().value("settings").toObject();
        }

        void EditMask(QJsonArray &masks, const QString &type, const QJsonObject &settings)
        {
            const int i = MaskIndex(masks, type);
            if (i >= 0)
            {
                if (settings.isEmpty())
                    masks.removeAt(i);
                else
                {
                    auto mask = masks.at(i).toObject();
                    mask["settings"] = settings;
                    masks[i] = mask;
                }
                return;
            }
            if (!settings.isEmpty())
                masks.insert(type == "udphop" ? masks.size() : 0, QJsonObject{ { "type", type }, { "settings", settings } });
        }

        void SetObject(QJsonObject &parent, const QString &key, const QJsonObject &value)
        {
            if (value.isEmpty())
                parent.remove(key);
            else
                parent.insert(key, value);
        }
    } // namespace

    bool IsShareLink(const QString &link)
    {
        return link.startsWith("hy2://", Qt::CaseInsensitive) || link.startsWith("hysteria2://", Qt::CaseInsensitive);
    }

    Profile ReadProfile(const QJsonObject &settings, const QJsonObject &stream)
    {
        const auto tls = stream.value("tlsSettings").toObject();
        const auto finalMask = stream.value("finalmask").toObject();
        const auto masks = finalMask.value("udp").toArray();
        const auto obfs = MaskSettings(masks, "salamander");
        const auto hop = MaskSettings(masks, "udphop");
        const auto quic = finalMask.value("quicParams").toObject();
        Profile p;
        p.host = settings.value("address").toString();
        p.port = settings.value("port").toInt(443);
        p.auth = stream.value("hysteriaSettings").toObject().value("auth").toString();
        p.serverName = tls.value("serverName").toString();
        p.certificatePin = tls.value("pinnedPeerCertSha256").toString();
        p.ech = tls.value("echConfigList").toString();
        p.salamanderPassword = obfs.value("password").toString();
        p.geckoSize = obfs.value("packetSize").toVariant().toString();
        p.hopPorts = hop.value("remotePorts").toVariant().toString();
        p.hopInterval = hop.value("interval").toVariant().toString();
        p.upMbps = Mbps(quic.value("brutalUp").toString(), true);
        p.downMbps = Mbps(quic.value("brutalDown").toString(), true);
        p.congestion = quic.value("congestion").toString().toLower();
        p.bbrProfile = quic.value("bbrProfile").toString().toLower();
        p.idleTimeout = quic.value("maxIdleTimeout").toInt();
        p.keepAlive = quic.value("keepAlivePeriod").toInt();
        p.disableMtuDiscovery = quic.value("disablePathMTUDiscovery").toBool();
        p.disableGso = quic.value("disableGSO").toBool();
        return p;
    }

    QString ValidationError(const Profile &profile)
    {
        QUrl endpoint;
        endpoint.setScheme("hy2");
        endpoint.setHost(profile.host);
        if (!endpoint.isValid() || endpoint.host().isEmpty())
            return QCoreApplication::translate("Hysteria2", "Enter a valid Hysteria2 server address.");
        if (profile.port < 1 || profile.port > 65535)
            return QCoreApplication::translate("Hysteria2", "The Hysteria2 port must be between 1 and 65535.");
        if (!profile.hopPorts.isEmpty() && FirstPort(profile.hopPorts) == 0)
            return QCoreApplication::translate("Hysteria2", "Enter valid hopping ports, for example 443,5000-5010.");
        if (!profile.hopInterval.isEmpty() && !ValidRange(profile.hopInterval, 5, std::numeric_limits<int>::max()))
            return QCoreApplication::translate("Hysteria2", "Enter a hop interval of at least 5 seconds, for example 30 or 30-60.");
        if (!profile.geckoSize.isEmpty() && (!ValidRange(profile.geckoSize, 1, 2048) || profile.salamanderPassword.isEmpty()))
            return QCoreApplication::translate("Hysteria2", "Gecko requires a password and packet sizes from 1 to 2048 bytes.");
        if (!profile.ech.isEmpty() && !profile.ech.contains("://") && !ValidEch(profile.ech))
            return QCoreApplication::translate("Hysteria2", "Enter a Base64-encoded ECH configuration list.");
        for (const auto &rate : { profile.upMbps, profile.downMbps })
        {
            if (rate.isEmpty())
                continue;
            static const QRegularExpression number(QStringLiteral("^[0-9]+(?:[.][0-9]+)?$"));
            if (!number.match(rate).hasMatch() || rate.toDouble() < 0.5 || rate.toDouble() >= std::ldexp(1.0, 64 - 20))
                return QCoreApplication::translate("Hysteria2", "Enter at least 0.5 Mbps or leave the bandwidth blank for automatic control.");
        }
        if (profile.congestion == "force-brutal" && profile.upMbps.isEmpty())
            return QCoreApplication::translate("Hysteria2", "Force Brutal requires an upload speed.");
        if (profile.idleTimeout && (profile.idleTimeout < 4 || profile.idleTimeout > 120))
            return QCoreApplication::translate("Hysteria2", "Idle timeout must be 4–120 seconds.");
        if (profile.keepAlive && (profile.keepAlive < 2 || profile.keepAlive > 60))
            return QCoreApplication::translate("Hysteria2", "Keep-alive must be 2–60 seconds.");
        if (!profile.certificatePin.isEmpty())
        {
            static const QRegularExpression hash(QStringLiteral("^[0-9a-fA-F]{64}$"));
            for (const auto &pin : profile.certificatePin.split(QLatin1Char(',')))
                if (!hash.match(tls::NormalizeCertificatePin(pin)).hasMatch())
                    return QCoreApplication::translate("Hysteria2", "A certificate pin must contain a 64-digit hexadecimal SHA-256 fingerprint.");
        }
        return {};
    }

    QJsonObject BuildSettings(const Profile &profile, QJsonObject original)
    {
        original.insert("version", 2);
        original.insert("address", profile.host);
        original.insert("port", profile.port);
        return original;
    }

    QJsonObject BuildStream(const Profile &profile, QJsonObject original)
    {
        const auto previous = ReadProfile({}, original);
        original.insert("network", "hysteria");
        original.insert("security", "tls");

        auto transport = original.value("hysteriaSettings").toObject();
        transport.insert("version", 2);
        SetOptional(transport, "auth", profile.auth);
        original.insert("hysteriaSettings", transport);

        auto tls = original.value("tlsSettings").toObject();
        auto serverName = profile.serverName;
        if (!profile.certificatePin.isEmpty() && serverName.isEmpty() && tls.value("verifyPeerCertByName").toString().trimmed().isEmpty())
            serverName = profile.host;
        SetOptional(tls, "serverName", serverName);
        SetOptional(tls, "pinnedPeerCertSha256", profile.certificatePin);
        if (previous.ech != profile.ech)
            SetOptional(tls, "echConfigList", profile.ech);
        SetObject(original, "tlsSettings", tls);

        auto finalMask = original.value("finalmask").toObject();
        auto masks = finalMask.value("udp").toArray();
        if (profile.salamanderPassword != previous.salamanderPassword || profile.geckoSize != previous.geckoSize)
        {
            auto obfs = MaskSettings(masks, "salamander");
            SetOptional(obfs, "password", profile.salamanderPassword);
            SetOptional(obfs, "packetSize", profile.geckoSize);
            EditMask(masks, "salamander", profile.salamanderPassword.isEmpty() ? QJsonObject{} : obfs);
        }
        if (profile.hopPorts != previous.hopPorts || profile.hopInterval != previous.hopInterval)
        {
            auto hop = MaskSettings(masks, "udphop");
            if (!hop.contains("mode"))
                hop["mode"] = "intervalLocal,intervalRemote";
            SetOptional(hop, "remotePorts", profile.hopPorts);
            if (profile.hopInterval != previous.hopInterval)
                SetOptional(hop, "interval", profile.hopInterval);
            EditMask(masks, "udphop", profile.hopPorts.isEmpty() ? QJsonObject{} : hop);
        }
        if (masks != finalMask.value("udp").toArray())
        {
            if (masks.isEmpty())
                finalMask.remove("udp");
            else
                finalMask["udp"] = masks;
        }

        auto quic = finalMask.value("quicParams").toObject();
        const auto update = [&](const QString &key, const auto &before, const auto &after)
        {
            if (before != after)
            {
                if (after)
                    quic.insert(key, after);
                else
                    quic.remove(key);
            }
        };
        const auto rate = [](const QString &value) { return value.isEmpty() ? QString() : value + " mbps"; };
        if (profile.upMbps != previous.upMbps)
            SetOptional(quic, "brutalUp", rate(profile.upMbps));
        if (profile.downMbps != previous.downMbps)
            SetOptional(quic, "brutalDown", rate(profile.downMbps));
        if (profile.congestion != previous.congestion)
            SetOptional(quic, "congestion", profile.congestion);
        if (profile.bbrProfile != previous.bbrProfile)
            SetOptional(quic, "bbrProfile", profile.bbrProfile);
        update("maxIdleTimeout", previous.idleTimeout, profile.idleTimeout);
        update("keepAlivePeriod", previous.keepAlive, profile.keepAlive);
        update("disablePathMTUDiscovery", previous.disableMtuDiscovery, profile.disableMtuDiscovery);
        update("disableGSO", previous.disableGso, profile.disableGso);
        if (quic != finalMask.value("quicParams").toObject())
            SetObject(finalMask, "quicParams", quic);
        if (finalMask != original.value("finalmask").toObject())
            SetObject(original, "finalmask", finalMask);
        return original;
    }

    QJsonObject ParseShareLink(const QString &link, QString *name, QString *error)
    {
        error->clear();
        const auto fail = [error](const char *message)
        {
            *error = QCoreApplication::translate("Hysteria2", message);
            return QJsonObject{};
        };

        if (!IsShareLink(link))
            return fail("Expected a hy2:// or hysteria2:// link.");

        // A Hysteria URI can place comma-separated port ranges in its authority.
        // Substitute the first port before passing the standard URI parts to Qt.
        const auto start = link.indexOf("://") + 3;
        static const QRegularExpression authorityEnd(QStringLiteral("[/?#]"));
        const auto end = link.indexOf(authorityEnd, start);
        const auto authority = link.mid(start, end < 0 ? -1 : end - start);
        const auto separator = authority.lastIndexOf(QLatin1Char(':'));
        Profile profile;
        QString standardUri = link;
        if (separator > qMax(authority.lastIndexOf(QLatin1Char('@')), authority.lastIndexOf(QLatin1Char(']'))))
        {
            const auto ports = authority.mid(separator + 1);
            const auto first = FirstPort(ports);
            if (first == 0)
                return fail("Invalid Hysteria2 port or port range.");
            if (ports.contains(QLatin1Char(',')) || ports.contains(QLatin1Char('-')))
                profile.hopPorts = ports;
            standardUri.replace(start + separator + 1, ports.size(), QString::number(first));
        }

        const QUrl uri(standardUri, QUrl::StrictMode);
        if (!uri.isValid() || uri.host().isEmpty() || (!uri.path().isEmpty() && uri.path() != "/"))
            return fail("Invalid Hysteria2 share link.");

        profile.host = uri.host();
        profile.port = uri.port(443);
        profile.auth = QUrl::fromPercentEncoding(uri.userInfo(QUrl::FullyEncoded).toUtf8());
        QMap<QString, QString> parameters;
        static const QSet<QString> supported{
            "sni",         "peer",          "pinsha256",     "insecure",        "obfs",           "obfs-password", "alpn",
            "ech",         "mport",         "mports",        "upmbps",          "downmbps",       "hop_interval",  "hop_interval_max",
            "bbr_profile", "minpacketsize", "maxpacketsize", "min_packet_size", "max_packet_size"
        };
        for (const auto &item : QUrlQuery(uri).queryItems(QUrl::FullyDecoded))
        {
            auto key = item.first.toLower();
            if (!supported.contains(key))
                return fail("Unsupported Hysteria2 link option. Import an Xray JSON configuration for advanced settings.");
            if (key == "mports")
                key = "mport";
            if (key == "minpacketsize" || key == "maxpacketsize")
                key = key.left(3) + "_packet_size";
            if (parameters.contains(key))
                return fail("A Hysteria2 link option appears more than once.");
            parameters.insert(key, item.second);
        }

        const auto peer = parameters.value("peer").trimmed();
        profile.serverName = parameters.value("sni", peer).trimmed();
        if (!peer.isEmpty() && peer.compare(profile.serverName, Qt::CaseInsensitive) != 0)
            return fail("Conflicting Hysteria2 peer and SNI values.");
        profile.ech = parameters.value("ech").trimmed();
        if (parameters.contains("ech") && !ValidEch(profile.ech))
            return fail("Invalid static ECH configuration list.");
        profile.upMbps = Mbps(parameters.value("upmbps"));
        profile.downMbps = Mbps(parameters.value("downmbps"));
        profile.bbrProfile = parameters.value("bbr_profile").toLower();
        if (!profile.bbrProfile.isEmpty() && profile.bbrProfile != "standard" && profile.bbrProfile != "conservative" &&
            profile.bbrProfile != "aggressive")
            return fail("Unknown Hysteria2 BBR profile.");

        if (parameters.contains("mport"))
        {
            const auto ports = parameters.value("mport").trimmed().replace(':', '-');
            if (ports.isEmpty() || (!profile.hopPorts.isEmpty() && profile.hopPorts != ports))
                return fail("Missing or conflicting Hysteria2 hopping ports.");
            profile.hopPorts = ports;
        }
        const auto seconds = [](QString text)
        {
            if (text.endsWith('s'))
                text.chop(1);
            return text;
        };
        profile.hopInterval = seconds(parameters.value("hop_interval"));
        if (parameters.contains("hop_interval_max"))
            profile.hopInterval += "-" + seconds(parameters.value("hop_interval_max"));
        if ((parameters.contains("hop_interval") || parameters.contains("hop_interval_max")) &&
            (profile.hopInterval.isEmpty() || profile.hopPorts.isEmpty()))
            return fail("A hop interval requires hopping ports and a duration in seconds.");

        profile.certificatePin = parameters.value("pinsha256").trimmed().remove('-');
        const auto insecure = parameters.value("insecure", "0");
        if (insecure != "0" && insecure != "1")
            return fail("Invalid Hysteria2 TLS verification option.");
        if (insecure == "1" && profile.certificatePin.isEmpty())
            return fail("This Hysteria2 link disables TLS verification. A valid certificate pin is required.");
        if (profile.certificatePin.contains(QLatin1Char(',')))
            return fail("A Hysteria2 share link accepts one certificate pin.");
        if (parameters.value("alpn", "h3") != "h3")
            return fail("Hysteria2 uses the h3 ALPN.");

        const auto obfs = parameters.value("obfs").toLower();
        profile.salamanderPassword = parameters.value("obfs-password");
        if (obfs == "salamander" || obfs == "gecko")
        {
            if (profile.salamanderPassword.isEmpty())
                return fail("The obfuscation password is missing.");
            if (obfs == "gecko")
                profile.geckoSize = parameters.value("min_packet_size", "512") + "-" + parameters.value("max_packet_size", "1200");
        }
        else if ((!obfs.isEmpty() && obfs != "none") || !profile.salamanderPassword.isEmpty())
            return fail("Unsupported Hysteria2 obfuscation.");
        if (obfs != "gecko" && (parameters.contains("min_packet_size") || parameters.contains("max_packet_size")))
            return fail("Packet sizes require Gecko obfuscation.");

        *error = ValidationError(profile);
        if (!error->isEmpty())
            return {};
        profile.certificatePin = tls::NormalizeCertificatePin(profile.certificatePin);

        const auto fragment = uri.fragment(QUrl::FullyDecoded);
        if (!fragment.isEmpty())
            *name = fragment;
        return { { "protocol", "hysteria" }, { "settings", BuildSettings(profile) }, { "streamSettings", BuildStream(profile) } };
    }

    QString SerializeShareLink(const QString &name, const QJsonObject &settings, const QJsonObject &stream)
    {
        const auto profile = ReadProfile(settings, stream);
        const auto jsonOnly = QCoreApplication::translate("Hysteria2", "(Hysteria2 settings require JSON export)");
        if (!ValidationError(profile).isEmpty() || profile.certificatePin.contains(','))
            return jsonOnly;
        const bool inlinePorts = !profile.hopPorts.isEmpty() && FirstPort(profile.hopPorts) == profile.port &&
                                 (profile.hopPorts.contains(',') || profile.hopPorts.contains('-'));

        QUrl uri;
        uri.setScheme("hysteria2");
        uri.setHost(profile.host);
        uri.setPort(profile.port);
        if (!profile.auth.isEmpty())
            uri.setUserName(profile.auth, QUrl::DecodedMode);
        uri.setFragment(name, QUrl::DecodedMode);

        QUrlQuery query;
        if (!profile.hopPorts.isEmpty() && !inlinePorts)
            query.addQueryItem("mport", profile.hopPorts);
        if (!profile.hopInterval.isEmpty())
        {
            query.addQueryItem("hop_interval", profile.hopInterval.section('-', 0, 0));
            if (profile.hopInterval.contains('-'))
                query.addQueryItem("hop_interval_max", profile.hopInterval.section('-', 1));
        }
        if (!profile.upMbps.isEmpty())
            query.addQueryItem("upmbps", profile.upMbps);
        if (!profile.downMbps.isEmpty())
            query.addQueryItem("downmbps", profile.downMbps);
        if (!profile.bbrProfile.isEmpty())
            query.addQueryItem("bbr_profile", profile.bbrProfile);
        if (!profile.ech.isEmpty())
            query.addQueryItem("ech", QString::fromLatin1(QUrl::toPercentEncoding(profile.ech)));
        if (!profile.serverName.isEmpty())
            query.addQueryItem("sni", profile.serverName);
        if (!profile.certificatePin.isEmpty())
        {
            query.addQueryItem("pinSHA256", tls::NormalizeCertificatePin(profile.certificatePin));
            query.addQueryItem("insecure", "1");
        }
        if (!profile.salamanderPassword.isEmpty())
        {
            query.addQueryItem("obfs", profile.geckoSize.isEmpty() ? "salamander" : "gecko");
            if (!profile.geckoSize.isEmpty() && profile.geckoSize != "512-1200")
            {
                query.addQueryItem("minPacketSize", profile.geckoSize.section('-', 0, 0));
                query.addQueryItem("maxPacketSize", profile.geckoSize.section('-', -1));
            }
            query.addQueryItem("obfs-password", QString::fromLatin1(QUrl::toPercentEncoding(profile.salamanderPassword)));
        }
        if (!query.isEmpty())
            uri.setQuery(query);

        auto encoded = uri.toString(QUrl::FullyEncoded);
        if (inlinePorts)
        {
            const auto port = QString::number(profile.port);
            const auto start = QStringLiteral("hysteria2://").size() + uri.authority(QUrl::FullyEncoded).size() - port.size();
            encoded.replace(start, port.size(), profile.hopPorts);
        }
        // Never drop unrepresentable Xray fields or change the order of UDP masks.
        QString alias, error;
        const auto restored = ParseShareLink(encoded, &alias, &error);
        if (restored.value("settings") != settings || restored.value("streamSettings") != stream)
            return jsonOnly;
        return encoded;
    }
} // namespace Qv2ray::base::hysteria2
