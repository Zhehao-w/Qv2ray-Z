#pragma once
#include <QColor>
#include <QPalette>

namespace Qv2ray::ui
{
    enum class Tone { Good, Warning, Error, Accent };
    inline QColor StatusColor(Tone tone, const QPalette &palette)
    {
        const bool dark = palette.color(QPalette::Window).lightness() < 128;
        switch (tone)
        {
            case Tone::Good: return QColor(dark ? "#59d59d" : "#11754b");
            case Tone::Warning: return QColor(dark ? "#ffc062" : "#955500");
            case Tone::Error: return QColor(dark ? "#ff8888" : "#bf303d");
            case Tone::Accent: return QColor(dark ? "#79bcff" : "#2064ab");
        }
        Q_UNREACHABLE();
    }

    inline QColor LatencyColor(int ms, const QPalette &palette)
    {
        return StatusColor(ms < 0 ? Tone::Error : ms < 150 ? Tone::Good : ms < 300 ? Tone::Accent : Tone::Warning, palette);
    }
}
