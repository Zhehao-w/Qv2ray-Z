#pragma once

#include <QJsonObject>
#include <QString>

namespace Qv2ray::base::hysteria2
{
    struct Profile
    {
        QString host;
        int port = 443;
        QString auth;
        QString serverName;
        QString certificatePin;
        QString salamanderPassword;
        QString hopPorts;
        QString hopInterval;
        QString geckoSize;
        QString ech;
        QString upMbps;
        QString downMbps;
        QString congestion;
        QString bbrProfile;
        int idleTimeout = 0;
        int keepAlive = 0;
        bool disableMtuDiscovery = false;
        bool disableGso = false;
    };

    bool IsShareLink(const QString &link);
    Profile ReadProfile(const QJsonObject &settings, const QJsonObject &stream);
    QString ValidationError(const Profile &profile);
    QJsonObject BuildSettings(const Profile &profile, QJsonObject original = {});
    QJsonObject BuildStream(const Profile &profile, QJsonObject original = {});
    QJsonObject ParseShareLink(const QString &link, QString *name, QString *error);
    QString SerializeShareLink(const QString &name, const QJsonObject &settings, const QJsonObject &stream);
} // namespace Qv2ray::base::hysteria2
