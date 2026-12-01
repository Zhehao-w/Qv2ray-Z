#pragma once

#include <QString>

namespace Qv2ray::base::tls
{
    // Xray accepts SHA-256 fingerprints with OpenSSL-style colon separators.
    inline QString NormalizeCertificatePin(const QString &pin)
    {
        return pin.trimmed().remove(QLatin1Char(':'));
    }
}
