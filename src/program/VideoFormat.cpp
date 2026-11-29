#include "VideoFormat.h"

#include <QRegularExpression>

#include <cmath>

namespace obc::program {

namespace {

struct Row {
    const char *id;
    int w, h;
    bool interlaced;
    qint64 frameNum, frameDen;
};

// vectors/formats.json (OO§2.1).
const Row kFormats[] = {
    {"1080I_5000_SMPTE274", 1920, 1080, true, 25, 1},
    {"1080I_5994_SMPTE274", 1920, 1080, true, 30000, 1001},
    {"1080I_6000_SMPTE274", 1920, 1080, true, 30, 1},
    {"1080P_5000_SMPTE424M", 1920, 1080, false, 50, 1},
    {"1080P_5994_SMPTE424M", 1920, 1080, false, 60000, 1001},
    {"1080P_6000_SMPTE424M", 1920, 1080, false, 60, 1},
    {"720P_5000_SMPTE296", 1280, 720, false, 50, 1},
    {"720P_5994_SMPTE296", 1280, 720, false, 60000, 1001},
    {"720P_6000_SMPTE296", 1280, 720, false, 60, 1},
    {"2160P_5000_SMPTE2036_UHDTV1", 3840, 2160, false, 50, 1},
    {"2160P_5994_SMPTE2036_UHDTV1", 3840, 2160, false, 60000, 1001},
    {"2160P_6000_SMPTE2036_UHDTV1", 3840, 2160, false, 60, 1},
    // O5§8: identifiers seen in the engine [X]; quad-link naming = the same raster [I], 4K = 4096 × 2160 [I].
    {"2160P_5000_SMPTE425_5_UHDTV1", 3840, 2160, false, 50, 1},
    {"2160P_5994_SMPTE425_5_UHDTV1", 3840, 2160, false, 60000, 1001},
    {"2160P_6000_SMPTE425_5_UHDTV1", 3840, 2160, false, 60, 1},
    {"2160P_2500_UHDTV1", 3840, 2160, false, 25, 1},
    {"2160P_2997_UHDTV1", 3840, 2160, false, 30000, 1001},
    {"2160P_3000_UHDTV1", 3840, 2160, false, 30, 1},
    {"2160P_5000_4K", 4096, 2160, false, 50, 1},
    {"2160P_5000_SMPTE2036_4K", 4096, 2160, false, 50, 1},
    {"2160P_5994_4K", 4096, 2160, false, 60000, 1001},
    {"2160P_5994_SMPTE2036_4K", 4096, 2160, false, 60000, 1001},
    {"2160P_6000_4K", 4096, 2160, false, 60, 1},
    {"2160P_6000_SMPTE2036_4K", 4096, 2160, false, 60, 1},
    // The 3G low rates (config-output-formats.md §1.5).
    {"1080P_23976_SMPTE274", 1920, 1080, false, 24000, 1001},
    {"1080P_2400_SMPTE274", 1920, 1080, false, 24, 1},
    {"1080P_2500_SMPTE274", 1920, 1080, false, 25, 1},
    {"1080P_2997_SMPTE274", 1920, 1080, false, 30000, 1001},
    {"1080P_3000_SMPTE274", 1920, 1080, false, 30, 1},
    {"576I_5000_SMPTE259_PAL", 720, 576, true, 25, 1},
    {"480I_5994_SMPTE259_NTSC", 720, 486, true, 30000, 1001},
};

Rational fromDouble(double hz)
{
    // The NTSC-family rates as exact rationals; others to 1/1000 Hz.
    for (int base : {24, 30, 60, 120})
        if (std::fabs(hz - base * 1000.0 / 1001.0) < 0.0006)
            return {qint64(base) * 1000, 1001};
    return {qint64(std::llround(hz * 1000)), 1000};
}

} // namespace

std::optional<VideoFormat> VideoFormat::fromId(const QString &idIn, QSize fullscreenSize)
{
    const QString id = idIn.trimmed().toUpper();
    for (const Row &r : kFormats)
        if (id == QLatin1String(r.id)) {
            VideoFormat f;
            f.id = id;
            f.size = QSize(r.w, r.h);
            f.interlaced = r.interlaced;
            f.topFieldFirst = r.h >= 720; // HD TFF; SD: bottom field first for 486 lines, TFF for PAL [I]
            if (r.h == 486)
                f.topFieldFirst = false;
            f.frameRate = {r.frameNum, r.frameDen};
            f.clockRate = r.interlaced ? Rational{r.frameNum * 2, r.frameDen} : f.frameRate;
            f.aspect = r.w == 4096 ? 4096.0 / 2160.0 : r.w >= 1280 ? 16.0 / 9.0 : 4.0 / 3.0; // 4K: 256:135
            return f;
        }
    // `FULLSCREEN [rate]` (50 without a rate) and `USER_DEFINED w h rate x y`
    // (config-output-formats.md §1.2); the id is the canonical file form.
    static const QRegularExpression full(QStringLiteral("^FULLSCREEN(?:\\s+([0-9]+(?:\\.[0-9]*)?))?$"));
    if (const auto m = full.match(id); m.hasMatch()) {
        const double hz = m.captured(1).isEmpty() ? 50.0 : m.captured(1).toDouble();
        if (hz <= 0 || fullscreenSize.isEmpty())
            return std::nullopt;
        VideoFormat f;
        f.kind = Kind::Fullscreen;
        f.size = fullscreenSize;
        f.frameRate = f.clockRate = fromDouble(hz);
        f.aspect = double(fullscreenSize.width()) / fullscreenSize.height();
        f.id = QStringLiteral("FULLSCREEN %1").arg(hz, 0, 'f', 6);
        return f;
    }
    static const QRegularExpression user(QStringLiteral(
        "^USER_DEFINED\\s+([0-9.]+)\\s+([0-9.]+)\\s+([0-9]+(?:\\.[0-9]*)?)\\s+(-?[0-9]+)\\s+(-?[0-9]+)$"));
    if (const auto m = user.match(id); m.hasMatch()) {
        const int w = std::max(1, int(m.captured(1).toDouble()));
        const int h = std::max(1, int(m.captured(2).toDouble()));
        const double hz = std::max(1.0, m.captured(3).toDouble());
        if (w > 16384 || h > 16384)
            return std::nullopt;
        VideoFormat f;
        f.kind = Kind::UserDefined;
        f.size = QSize(w, h);
        f.frameRate = f.clockRate = fromDouble(hz);
        f.aspect = double(w) / h;
        f.offset = QPoint(m.captured(4).toInt(), m.captured(5).toInt());
        f.id = QStringLiteral("USER_DEFINED %1 %2 %3 %4 %5").arg(w).arg(h).arg(hz, 0, 'f', 2).arg(f.offset.x()).arg(f.offset.y());
        return f;
    }
    return std::nullopt;
}

QString VideoFormat::keyword() const
{
    switch (kind) {
    case Kind::Fullscreen:
        return QStringLiteral("FULLSCREEN");
    case Kind::UserDefined:
        return QStringLiteral("USER_DEFINED");
    case Kind::Named:
        break;
    }
    return id;
}

QString VideoFormat::supportedFormats()
{
    // config-output-formats.md §1.5, all groups (no video hardware limits OBC).
    return QStringLiteral("480I_5994_SMPTE259_NTSC:4ZU3 480I_5994_SMPTE259_NTSC:16ZU9 576I_5000_SMPTE259_PAL:4ZU3 "
                          "576I_5000_SMPTE259_PAL:16ZU9 720P_5000_SMPTE296 720P_5994_SMPTE296 720P_6000_SMPTE296 "
                          "1080I_5000_SMPTE274 1080I_5994_SMPTE274 1080I_6000_SMPTE274 1080P_23976_SMPTE274 1080P_2400_SMPTE274 "
                          "1080P_2500_SMPTE274 1080P_2997_SMPTE274 1080P_3000_SMPTE274 1080P_5000_SMPTE424M 1080P_5994_SMPTE424M "
                          "1080P_6000_SMPTE424M 2160P_2500_UHDTV1 2160P_2997_UHDTV1 2160P_3000_UHDTV1 2160P_5000_SMPTE2036_UHDTV1 "
                          "2160P_5994_SMPTE2036_UHDTV1 2160P_6000_SMPTE2036_UHDTV1 2160P_5000_SMPTE2036_4K 2160P_5994_SMPTE2036_4K "
                          "2160P_6000_SMPTE2036_4K FULLSCREEN USER_DEFINED");
}

QStringList VideoFormat::knownIds()
{
    QStringList out;
    for (const Row &r : kFormats)
        out << QLatin1String(r.id);
    out << QStringLiteral("FULLSCREEN [<rate>]") << QStringLiteral("USER_DEFINED <w> <h> <rate> <x> <y>");
    return out;
}

VideoFormat VideoFormat::custom(QSize size, Rational rate, bool interlaced)
{
    VideoFormat f;
    f.id = QStringLiteral("CUSTOM_%1x%2_%3").arg(size.width()).arg(size.height()).arg(rate.toString());
    f.size = size;
    f.interlaced = interlaced;
    f.clockRate = rate;
    f.frameRate = interlaced ? Rational{rate.num, rate.den * 2} : rate;
    f.aspect = double(size.width()) / std::max(1, size.height());
    return f;
}

} // namespace obc::program
