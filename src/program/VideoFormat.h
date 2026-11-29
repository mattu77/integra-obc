// Program video formats (specs/output/outputs.md OO§2, vectors/formats.json):
// the engine's identifiers, frame size, scan, exact rates.
#pragma once

#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

namespace obc::program {

// An exact rate (frames or fields per second), e.g. 60000/1001.
struct Rational {
    qint64 num = 0;
    qint64 den = 1;
    double toDouble() const { return den ? double(num) / double(den) : 0.0; }
    bool isValid() const { return num > 0 && den > 0; }
    bool operator==(const Rational &o) const { return num * o.den == o.num * den; }
    QString toString() const { return QStringLiteral("%1/%2").arg(num).arg(den); }
};

struct VideoFormat {
    enum class Kind { Named, Fullscreen, UserDefined };
    Kind kind = Kind::Named;
    QString id;                 // "1080P_6000_SMPTE424M", "FULLSCREEN 50.000000", "USER_DEFINED 1920 1080 50.00 0 0"
    QSize size{1920, 1080};
    bool interlaced = false;
    bool topFieldFirst = true;  // interlaced HD: TFF (SMPTE 274)
    Rational frameRate{60, 1};  // frames per second
    Rational clockRate{60, 1};  // the program clock: fields/s when interlaced (OT§1)
    double aspect = 16.0 / 9.0; // display aspect (output_aspect)
    QPoint offset;              // USER_DEFINED offset X / Y (kept and reported)

    bool isValid() const { return !size.isEmpty() && clockRate.isValid(); }
    // The period of the program clock in nanoseconds (rounded; the clock itself is exact).
    qint64 periodNs() const { return clockRate.isValid() ? qint64(1e9 * double(clockRate.den) / double(clockRate.num) + 0.5) : 0; }

    // The engine identifier (§2.1) → format; `FULLSCREEN <rate>` takes `fullscreenSize`.
    static std::optional<VideoFormat> fromId(const QString &id, QSize fullscreenSize = QSize(1920, 1080));
    static QStringList knownIds();
    // CONFIGURATION*VIDEO*OUTPUT GET: the identifier, or FULLSCREEN / USER_DEFINED alone.
    QString keyword() const;
    // CONFIGURATION*VIDEO*SUPPORTED_FORMATS GET.
    static QString supportedFormats();
    // A custom format (tests, small windows): not one of the engine identifiers.
    static VideoFormat custom(QSize size, Rational rate, bool interlaced = false);
};

} // namespace obc::program
