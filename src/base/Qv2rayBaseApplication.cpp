#include "base/QvBuildInfo.hpp"
#include "Qv2rayBaseApplication.hpp"

#include "core/settings/SettingsBackend.hpp"
#include "utils/QvHelpers.hpp"

#define QV_MODULE_NAME "BaseApplication"
Qv2rayApplicationInterface::Qv2rayApplicationInterface()
{
    ConfigObject = new Qv2rayConfigObject;
    QvCoreApplication = this;
    LOG("Qv2ray-Z", Qv2ray::base::build::Version(), "on", QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture());
    DEBUG("Qv2ray-Z Start Time: ", QTime::currentTime().msecsSinceStartOfDay());
    DEBUG("QV2RAY_BUILD_INFO", Qv2ray::base::build::Description());
    DEBUG("QV2RAY_BUILD_EXTRA_INFO", Qv2ray::base::build::Id());
    DEBUG("QV2RAY_BUILD_NUMBER", QSTRN(Qv2ray::base::build::Number()));
    QStringList licenseList;
    licenseList << "This program comes with ABSOLUTELY NO WARRANTY.";
    licenseList << "This is free software, and you are welcome to redistribute it";
    licenseList << "under certain conditions.";
    licenseList << "Copyright (c) 2019-2021 Qv2ray Development Group.";
    licenseList << "Third-party libraries that have been used in this program can be found in the About page.";
    LOG(licenseList.join(NEWLINE));
}

Qv2rayApplicationInterface::~Qv2rayApplicationInterface()
{
    delete ConfigObject;
    QvCoreApplication = nullptr;
}
