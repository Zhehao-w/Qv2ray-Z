#pragma once
#include "base/Qv2rayBase.hpp"
namespace Qv2ray::core::connection::connectionIO
{
    bool HasValidOutbounds(const QJsonObject &root);
    CONFIGROOT ConvertConfigFromFile(const QString &sourceFilePath, bool importComplex);
} // namespace Qv2ray::core::connection::connectionIO

using namespace Qv2ray::core::connection;
using namespace Qv2ray::core::connection::connectionIO;
