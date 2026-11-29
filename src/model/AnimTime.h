// Time on the animation wire (specs/protocol/animation-commands.md §1):
// every time is seconds; the field rate comes from CONFIGURATION*VIDEO*OUTPUT;
// the engine accepts several Timecode argument forms and silently turns the
// invalid ones into 0 ("25f" is 25 *seconds*). OBC only ever sends plain
// seconds (C locale) or "f<n>"; the parser below mirrors the engine so that
// user input can be validated and the vectors can be checked. Pure functions.
#pragma once

#include <QString>

#include <optional>

namespace obc::anim {

struct FieldRate {
    double fieldsPerSecond = 50.0; // 1080I_5000 -> 50 fields, 25 frames
    double framesPerSecond = 25.0;
    bool interlaced = true;
    bool known = false; // false: the defaults above (50i) are assumed

    // "1080I_5000_SMPTE274" -> 50 fields / 25 frames, interlaced;
    // "1080P_5000…" / "PSF" -> 50 / 50 [I]; "5994" = 59.94 [I] (A§1.2).
    static FieldRate fromVideoOutput(const QString &config);
    double fieldDuration() const { return 1.0 / fieldsPerSecond; }
    double halfField() const { return 0.5 / fieldsPerSecond; }
};

enum class TimeUnit { Seconds, Frames, Fields };

// What the engine stores for a Timecode argument (A§1.1). `valid` is false
// for the forms it silently turns into 0 (s2, T1.5, 1:00, named …).
struct ParsedTime {
    double seconds = 0;
    bool valid = false;
};
ParsedTime engineTimecode(const QString &arg, const FieldRate &rate);

// Wire form of a time (A§1.1 "OBC rule"): plain seconds, C locale, up to 12
// significant digits, never an exponent for normal ranges ("1.5", "0", "-0.2").
QString wireTime(double seconds);
// "f<n>" for whole fields (n >= 0).
QString wireFields(qint64 fields);

qint64 toFields(double seconds, const FieldRate &rate); // rounded to the nearest field
double fromFields(qint64 fields, const FieldRate &rate);
double snapToField(double seconds, const FieldRate &rate);
// Same time within half a field (keyed-at-current-time, occupied times).
bool sameTime(double a, double b, const FieldRate &rate);

// Display in the stage's unit: seconds with `decimals`, "F 37" frames, "f 75" fields.
QString formatTime(double seconds, TimeUnit unit, const FieldRate &rate, int decimals = 2);
// "hh:mm:ss:ff" (frames) as the object editors show it.
QString formatTimecode(double seconds, const FieldRate &rate);
// A time typed by the user in the current unit: a plain number is in `unit`;
// "2s", "f50", "F25" (frames), "hh:mm:ss:ff" and expressions are accepted.
std::optional<double> parseUserTime(const QString &text, TimeUnit unit, const FieldRate &rate);

} // namespace obc::anim
