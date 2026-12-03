#pragma once
#include "base/Qv2rayBase.hpp"

namespace Qv2ray::core::config
{
    constexpr int OldestMigratableConfigVersion = 6;

    bool SaveGlobalSettings();
    bool SaveGlobalSettings(const Qv2rayConfigObject &settings);
    bool LocateConfiguration();
    void SetConfigDirPath(const QString &path);
    QString UpgradeSettingsVersion(QJsonObject &config, int fromVersion);
} // namespace Qv2ray::core::config

using namespace Qv2ray::core;
using namespace Qv2ray::core::config;
