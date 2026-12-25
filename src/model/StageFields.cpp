#include "StageFields.h"

#include <algorithm>

namespace obc::anim {

using props::FieldDef;

namespace {

pv::EnumItems items(std::initializer_list<std::pair<const char *, const char *>> list)
{
    pv::EnumItems out;
    for (const auto &[n, l] : list)
        out.append({QString::fromLatin1(n), QString::fromUtf8(l)});
    return out;
}

FieldDef timeField(const QString &undo)
{
    FieldDef f = FieldDef::number(QStringLiteral("TIME"), QStringLiteral("Time"), {}, 0);
    f.undoAs(undo);
    return f;
}

} // namespace

QList<FieldDef> directorFields()
{
    return {
        FieldDef::engineString(QStringLiteral("NAME"), QStringLiteral("Name")).undoAs(QStringLiteral("Rename Director")),
        FieldDef::number(QStringLiteral("OFFSET"), QStringLiteral("Offset"), 0.0).undoAs(QStringLiteral("Director Offset")),
        FieldDef::text(QStringLiteral("LENGTH"), QStringLiteral("Length")),
        FieldDef::number(QStringLiteral("TIME"), QStringLiteral("Timeline")).readonly(),
        FieldDef::enumeration(QStringLiteral("DIRECTION"), QStringLiteral("Direction"),
                              items({{"NORMAL", "Normal"}, {"REVERSE", "Reverse"}}), QStringLiteral("NORMAL"))
            .undoAs(QStringLiteral("Reverse")),
        FieldDef::boolean(QStringLiteral("AUTO_START"), QStringLiteral("Auto Start"), false),
        FieldDef::boolean(QStringLiteral("USE_SYSTEM_TIME"), QStringLiteral("Use System Time"), false),
    };
}

QList<FieldDef> channelFields(const QString &cls)
{
    QList<FieldDef> f = {
        FieldDef::boolean(QStringLiteral("PRE_SWING"), QStringLiteral("Swing In"), false),
        FieldDef::boolean(QStringLiteral("PRE_LOOP"), QStringLiteral("Loop In"), false),
        FieldDef::integer(QStringLiteral("PRE_LOOP_COUNTER"), QStringLiteral("Count In"), 1, 1, 1000000),
        FieldDef::boolean(QStringLiteral("PRE_LOOP_INFINITE"), QStringLiteral("Infinite In"), false),
        FieldDef::boolean(QStringLiteral("POST_SWING"), QStringLiteral("Swing Out"), false),
        FieldDef::boolean(QStringLiteral("POST_LOOP"), QStringLiteral("Loop Out"), false),
        FieldDef::integer(QStringLiteral("POST_LOOP_COUNTER"), QStringLiteral("Count Out"), 1, 1, 1000000),
        FieldDef::boolean(QStringLiteral("POST_LOOP_INFINITE"), QStringLiteral("Infinite Out"), false),
        FieldDef::enumeration(QStringLiteral("LOOP_TYPE"), QStringLiteral("Loop from"),
                              items({{"LOOP_FROM_ZERO", "Zero"}, {"LOOP_FROM_FIRST_KEYFRAME", "First Key"}}),
                              QStringLiteral("LOOP_FROM_ZERO")),
    };
    if (cls == QLatin1String("CChannelPos")) {
        f << FieldDef::boolean(QStringLiteral("CLOSE_PATH"), QStringLiteral("Closed Path"), false)
          << FieldDef::boolean(QStringLiteral("AUTO_REARRANGE"), QStringLiteral("Auto Rearrange"), true);
    }
    if (cls == QLatin1String("CChannelInt"))
        f << FieldDef::boolean(QStringLiteral("INTEGER_INTERPOLATION"), QStringLiteral("Interpolation"));
    for (FieldDef &d : f)
        if (d.undoLabel.isEmpty())
            d.undoLabel = d.label;
    return f;
}

QList<FieldDef> handleFields(const QString &object, const QString &labelPrefix)
{
    const QString p = object + u'*';
    const QString undo = QStringLiteral("Keyframe Handles");
    const QString lp = labelPrefix.isEmpty() ? QString() : labelPrefix + u' ';
    return {
        FieldDef::enumeration(p + QStringLiteral("LEFT_MODE"), lp + QStringLiteral("Left"),
                              items({{"SMOOTH", "Smooth"}, {"LINEAR", "Linear"}}))
            .undoAs(undo),
        FieldDef::enumeration(p + QStringLiteral("RIGHT_MODE"), lp + QStringLiteral("Right"),
                              items({{"SMOOTH", "Smooth"}, {"LINEAR", "Linear"}, {"JUMP", "Jump"}}))
            .undoAs(undo),
        FieldDef::number(p + QStringLiteral("LEFT_BIAS"), lp + QStringLiteral("Angle L")).undoAs(undo),
        FieldDef::number(p + QStringLiteral("RIGHT_BIAS"), lp + QStringLiteral("Angle R")).undoAs(undo),
        FieldDef::number(p + QStringLiteral("LEFT_WEIGHT"), lp + QStringLiteral("Weight L"), {}, 0).undoAs(undo),
        FieldDef::number(p + QStringLiteral("RIGHT_WEIGHT"), lp + QStringLiteral("Weight R"), {}, 0).undoAs(undo),
        FieldDef::enumeration(p + QStringLiteral("LOCK_MODE"), lp + QStringLiteral("Lock"),
                              items({{"SINGLE", "S"}, {"LOCKED", "L"}, {"MIRROR", "M"}}))
            .undoAs(undo),
    };
}

QList<FieldDef> keyFields(const QString &cls, int curve)
{
    QList<FieldDef> f = {
        FieldDef::engineString(QStringLiteral("NAME"), QStringLiteral("Name")).undoAs(QStringLiteral("Keyframe Name")),
        timeField(QStringLiteral("Keyframe Time")),
    };
    const QString value = QStringLiteral("Keyframe Value");
    if (cls == QLatin1String("CKeyframeAction")) {
        f << FieldDef::rawString(QStringLiteral("VALUE"), QStringLiteral("Command")).undoAs(value)
          << FieldDef::enumeration(QStringLiteral("MODE"), QStringLiteral("Type"), items({{"COMMAND", "Command"}, {"TASK", "Task"}})).undoAs(value)
          << FieldDef::enumeration(QStringLiteral("DIRECTION"), QStringLiteral("Dir"), items({{"BOTH", "Both"}, {"NORMAL", "Normal"}, {"REVERSE", "Reverse"}})).undoAs(value);
        return f;
    }
    if (cls == QLatin1String("CVKeyframePushButton")) {
        // A plugin button's key (Toggle `out`, `switch_in` …): it presses the button when a run of
        // its director passes it in this direction (plugins/transition-logic.md TL§1.5).
        f << FieldDef::enumeration(QStringLiteral("DIRECTION"), QStringLiteral("Direction"),
                                   items({{"NORMAL", "Normal"}, {"REVERSE", "Reverse"}, {"BOTH", "Both"}}),
                                   QStringLiteral("BOTH"))
                 .undoAs(QStringLiteral("Keyframe Direction"));
        return f;
    }
    if (cls == QLatin1String("CVKeyframeTarga3200Clip")) {
        // A stage clip key (clip-channels.md CL§4.2): timecodes as the engine prints them.
        f << FieldDef::rawString(QStringLiteral("CLIPNAME"), QStringLiteral("Clip")).undoAs(value)
          << FieldDef::text(QStringLiteral("TIME_END"), QStringLiteral("Time End"))
          << FieldDef::text(QStringLiteral("DURATION"), QStringLiteral("Duration"))
          << FieldDef::boolean(QStringLiteral("LOCK_CLIP_LENGTH"), QStringLiteral("Lock Clip Length"), false).undoAs(value)
          << FieldDef::boolean(QStringLiteral("BEFORE_START_SHOW_BLACK"), QStringLiteral("Before Start: Black"), false).undoAs(value)
          << FieldDef::boolean(QStringLiteral("AFTER_END_SHOW_BLACK"), QStringLiteral("After End: Black"), true).undoAs(value)
          << FieldDef::rawString(QStringLiteral("START"), QStringLiteral("Clip In")).undoAs(value)
          << FieldDef::rawString(QStringLiteral("END"), QStringLiteral("Clip Out")).undoAs(value)
          << FieldDef::integer(QStringLiteral("LOOPCOUNT"), QStringLiteral("Loop Count"), 0, -1, 1000000).undoAs(value)
          << FieldDef::rawString(QStringLiteral("LOOPIN"), QStringLiteral("Loop In")).undoAs(value)
          << FieldDef::rawString(QStringLiteral("LOOPOUT"), QStringLiteral("Loop Out")).undoAs(value);
        return f;
    }
    if (cls == QLatin1String("CKeyframePos")) {
        f << FieldDef::floats(QStringLiteral("XYZ"), QStringLiteral("Position"), 3).undoAs(value)
          << FieldDef::text(QStringLiteral("DISTANCE"), QStringLiteral("Distance %"))
          << FieldDef::boolean(QStringLiteral("LOCKED"), QStringLiteral("Manual Speed"), true)
                 .undoAs(QStringLiteral("Manual Speed"));
        f << handleFields(QStringLiteral("HANDLE"), QStringLiteral("Path"));
        f << handleFields(QStringLiteral("SPEED_HANDLE"), QStringLiteral("Speed"));
        return f;
    }
    if (cls == QLatin1String("CKeyframeRot")) {
        f << FieldDef::floats(QStringLiteral("XYZ"), QStringLiteral("Rotation"), 3).undoAs(value);
    } else if (cls == QLatin1String("CKeyframeScale")) {
        f << FieldDef::floats(QStringLiteral("XYZ"), QStringLiteral("Scale"), 3).undoAs(value)
          << FieldDef::boolean(QStringLiteral("LOCK"), QStringLiteral("Locked")).undoAs(value);
    } else if (cls == QLatin1String("CKeyframeFloat")) {
        f << FieldDef::number(QStringLiteral("VALUE"), QStringLiteral("Value")).undoAs(value);
    } else if (cls == QLatin1String("CKeyframeInt")) {
        FieldDef d = FieldDef::integer(QStringLiteral("VALUE"), QStringLiteral("Value"));
        d.integerDisplay = true;
        f << d.undoAs(value);
    } else if (cls == QLatin1String("CKeyframeBool")) {
        f << FieldDef::boolean(QStringLiteral("VALUE"), QStringLiteral("Value")).undoAs(value);
    } else if (cls == QLatin1String("CKeyframeColorRGBA")) {
        f << FieldDef::color(QStringLiteral("VALUE"), QStringLiteral("Color")).undoAs(value);
    } else if (cls == QLatin1String("CKeyframeColorRGB")) {
        f << FieldDef::color(QStringLiteral("VALUE"), QStringLiteral("Color"), {}, false).undoAs(value);
    } else if (cls == QLatin1String("CKeyframeMaterial")) {
        // Plugin colour / classic material: the diffuse colour and alpha % (A§5.5).
        f << FieldDef::color(QStringLiteral("VALUE*COLOR"), QStringLiteral("Color"), {}, false).undoAs(value)
          << FieldDef::number(QStringLiteral("VALUE*ALPHA"), QStringLiteral("Alpha %"), {}, 0, 100).undoAs(value);
        return f;
    } else {
        return f; // action keys and unknown classes: name and time only
    }
    const bool curves = cls != QLatin1String("CKeyframeBool") && cls != QLatin1String("CKeyframeInt");
    if (curves) {
        const QString obj = [&] {
            if (cls == QLatin1String("CKeyframeRot") || cls == QLatin1String("CKeyframeScale"))
                return QStringLiteral("HANDLE_") + QLatin1Char("XYZ"[std::clamp(curve, 0, 2)]);
            if (cls == QLatin1String("CKeyframeColorRGBA") || cls == QLatin1String("CKeyframeColorRGB"))
                return QStringLiteral("HANDLE_") + QLatin1Char("RGBA"[std::clamp(curve, 0, 3)]);
            return QStringLiteral("HANDLE");
        }();
        f << handleFields(obj, QString());
    }
    return f;
}

QList<FieldDef> eventFields()
{
    return {
        FieldDef::engineString(QStringLiteral("NAME"), QStringLiteral("Name")).undoAs(QStringLiteral("Event Name")),
        timeField(QStringLiteral("Event Time")),
        FieldDef::enumeration(QStringLiteral("VALUE"), QStringLiteral("Type"),
                              items({{"STOP", "Stop"},
                                     {"TAG", "Tag"},
                                     {"LOCAL_STOP", "Local Stop"},
                                     {"PAUSE", "Pause"},
                                     {"NEXT_SCENE", "Next Scene"}}))
            .undoAs(QStringLiteral("Event Type")),
        FieldDef::number(QStringLiteral("PAUSE_LENGTH"), QStringLiteral("Length"), {}, 0).undoAs(QStringLiteral("Pause Length")),
        FieldDef::enumeration(QStringLiteral("DIRECTION"), QStringLiteral("Direction"),
                              items({{"BOTH", "Both"}, {"NORMAL", "Normal"}, {"REVERSE", "Reverse"}}),
                              QStringLiteral("BOTH"))
            .undoAs(QStringLiteral("Event Direction")),
    };
}

QList<FieldDef> actorFields()
{
    return {FieldDef::number(QStringLiteral("ANIMATION*OFFSET"), QStringLiteral("Offset"), 0.0)
                .undoAt(props::UndoScope::Container)
                .undoAs(QStringLiteral("Actor Offset"))};
}

} // namespace obc::anim
