#include "Hysteria2Config.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>

namespace Qv2ray::base::hysteria2
{
    namespace
    {
        QString PinHex(QString pin)
        {
            return pin.trimmed().remove(QLatin1Char(':'));
        }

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

        QString MaskField(const QJsonArray &masks, const QString &type, const QString &field)
        {
            for (const auto &entry : masks)
            {
                const auto mask = entry.toObject();
                const auto settings = mask.value("settings").toObject();
                if (mask.value("type") != type)
                    continue;
                if (type == "salamander" && settings.contains("packetSize"))
                    continue;
                return settings.value(field).toVariant().toString();
            }
            return {};
        }

        void EditMask(QJsonArray &masks, const QString &type, const QString &field, const QString &value)
        {
            for (int i = 0; i < masks.size(); ++i)
            {
                auto mask = masks.at(i).toObject();
                auto settings = mask.value("settings").toObject();
                if (mask.value("type") != type || (type == "salamander" && settings.contains("packetSize")))
                    continue;
                if (value.isEmpty())
                    masks.removeAt(i);
                else
                {
                    settings.insert(field, value);
                    mask.insert("settings", settings);
                    masks[i] = mask;
                }
                return;
            }
            if (value.isEmpty())
                return;
            if (type == "udphop")
                masks.append(QJsonObject{ { "type", type }, { "settings", QJsonObject{ { "mode", "intervalRemote" }, { field, value } } } });
            else
                masks.prepend(QJsonObject{ { "type", type }, { "settings", QJsonObject{ { field, value } } } });
        }

        bool HasOnly(const QJsonObject &object, const QSet<QString> &keys)
        {
            for (auto it = object.constBegin(); it != object.constEnd(); ++it)
                if (!keys.contains(it.key()))
                    return false;
            return true;
        }
    }

    bool IsShareLink(const QString &link)
    {
        return link.startsWith("hy2://", Qt::CaseInsensitive) || link.startsWith("hysteria2://", Qt::CaseInsensitive);
    }

    Profile ReadProfile(const QJsonObject &settings, const QJsonObject &stream)
    {
        const auto tls = stream.value("tlsSettings").toObject();
        const auto masks = stream.value("finalmask").toObject().value("udp").toArray();
        return { settings.value("address").toString(),
                 settings.value("port").toInt(443),
                 stream.value("hysteriaSettings").toObject().value("auth").toString(),
                 tls.value("serverName").toString(),
                 tls.value("pinnedPeerCertSha256").toString(),
                 MaskField(masks, "salamander", "password"),
                 MaskField(masks, "udphop", "remotePorts") };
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
        if (!profile.certificatePin.isEmpty())
        {
            static const QRegularExpression hash(QStringLiteral("^[0-9a-fA-F]{64}$"));
            for (const auto &pin : profile.certificatePin.split(QLatin1Char(',')))
                if (!hash.match(PinHex(pin)).hasMatch())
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
        if (!tls.isEmpty())
            original.insert("tlsSettings", tls);
        else
            original.remove("tlsSettings");

        auto finalMask = original.value("finalmask").toObject();
        if (profile.salamanderPassword != previous.salamanderPassword || profile.hopPorts != previous.hopPorts)
        {
            auto masks = finalMask.value("udp").toArray();
            if (profile.salamanderPassword != previous.salamanderPassword)
                EditMask(masks, "salamander", "password", profile.salamanderPassword);
            if (profile.hopPorts != previous.hopPorts)
                EditMask(masks, "udphop", "remotePorts", profile.hopPorts);
            if (masks.isEmpty())
                finalMask.remove("udp");
            else
                finalMask.insert("udp", masks);
            if (finalMask.isEmpty())
                original.remove("finalmask");
            else
                original.insert("finalmask", finalMask);
        }
        return original;
    }

    QJsonObject ParseShareLink(const QString &link, QString *name, QString *error)
    {
        error->clear();
        const auto fail = [error](const char *message) {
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
        const auto items = QUrlQuery(uri).queryItems(QUrl::FullyDecoded);
        for (const auto &item : items)
        {
            const auto key = item.first.toLower();
            static const QSet<QString> supported{ "sni", "pinsha256", "insecure", "obfs", "obfs-password", "alpn" };
            if (!supported.contains(key))
                return fail("Unsupported Hysteria2 link option. Import an Xray JSON configuration for advanced settings.");
            if (parameters.contains(key))
                return fail("A Hysteria2 link option appears more than once.");
            parameters.insert(key, item.second);
        }

        profile.serverName = parameters.value("sni").trimmed();
        profile.certificatePin = parameters.value("pinsha256").trimmed();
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
        if (obfs == "salamander")
        {
            if (profile.salamanderPassword.isEmpty())
                return fail("The Salamander obfuscation password is missing.");
        }
        else if ((!obfs.isEmpty() && obfs != "none") || !profile.salamanderPassword.isEmpty())
            return fail("Unsupported Hysteria2 obfuscation. Use Salamander or import an Xray JSON configuration.");

        *error = ValidationError(profile);
        if (!error->isEmpty())
            return {};
        profile.certificatePin = PinHex(profile.certificatePin);

        const auto fragment = uri.fragment(QUrl::FullyDecoded);
        if (!fragment.isEmpty())
            *name = fragment;
        return { { "protocol", "hysteria" }, { "settings", BuildSettings(profile) }, { "streamSettings", BuildStream(profile) } };
    }

    QString SerializeShareLink(const QString &name, const QJsonObject &settings, const QJsonObject &stream)
    {
        const auto profile = ReadProfile(settings, stream);
        const auto transport = stream.value("hysteriaSettings").toObject();
        const auto tls = stream.value("tlsSettings").toObject();
        if (!ValidationError(profile).isEmpty() || settings.value("version").toInt() != 2 || transport.value("version").toInt() != 2 ||
            stream.value("network") != "hysteria" || stream.value("security") != "tls" ||
            !HasOnly(settings, { "version", "address", "port" }) || !HasOnly(transport, { "version", "auth" }) ||
            !HasOnly(stream, { "network", "security", "hysteriaSettings", "tlsSettings", "finalmask" }) ||
            !HasOnly(tls, { "serverName", "pinnedPeerCertSha256" }) || profile.certificatePin.contains(QLatin1Char(',')) ||
            stream.value("finalmask") != BuildStream(profile).value("finalmask") ||
            (!profile.hopPorts.isEmpty() && FirstPort(profile.hopPorts) != profile.port))
            return QCoreApplication::translate("Hysteria2", "(Hysteria2 settings require JSON export)");

        QUrl uri;
        uri.setScheme("hysteria2");
        uri.setHost(profile.host);
        uri.setPort(profile.port);
        if (!profile.auth.isEmpty())
            uri.setUserName(profile.auth, QUrl::DecodedMode);
        uri.setFragment(name, QUrl::DecodedMode);

        QUrlQuery query;
        if (!profile.serverName.isEmpty())
            query.addQueryItem("sni", profile.serverName);
        if (!profile.certificatePin.isEmpty())
        {
            query.addQueryItem("pinSHA256", PinHex(profile.certificatePin));
            query.addQueryItem("insecure", "1");
        }
        if (!profile.salamanderPassword.isEmpty())
        {
            query.addQueryItem("obfs", "salamander");
            query.addQueryItem("obfs-password", QString::fromLatin1(QUrl::toPercentEncoding(profile.salamanderPassword)));
        }
        if (!query.isEmpty())
            uri.setQuery(query);

        auto encoded = uri.toString(QUrl::FullyEncoded);
        if (!profile.hopPorts.isEmpty())
        {
            const auto port = QString::number(profile.port);
            const auto start = QStringLiteral("hysteria2://").size() + uri.authority(QUrl::FullyEncoded).size() - port.size();
            encoded.replace(start, port.size(), profile.hopPorts);
        }
        return encoded;
    }
} // namespace Qv2ray::base::hysteria2
