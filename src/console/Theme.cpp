#include "Theme.h"

namespace obc::console {

namespace {

// The Windows console's 16-colour palette ("Campbell" values), SC§2.3.
const std::array<QColor, 16> kCampbell = {
    QColor(12, 12, 12),    QColor(0, 55, 218),    QColor(19, 161, 14),   QColor(58, 150, 221),
    QColor(197, 15, 31),   QColor(136, 23, 152),  QColor(193, 156, 0),   QColor(204, 204, 204),
    QColor(118, 118, 118), QColor(59, 120, 255),  QColor(22, 198, 12),   QColor(97, 214, 214),
    QColor(231, 72, 86),   QColor(180, 0, 158),   QColor(249, 241, 165), QColor(242, 242, 242),
};

// The classic 16-colour palette (the dark variants OBC's additions use in theme `original`).
const std::array<QColor, 16> kClassic = {
    QColor(0, 0, 0),       QColor(0, 0, 128),     QColor(0, 128, 0),     QColor(0, 128, 128),
    QColor(128, 0, 0),     QColor(128, 0, 128),   QColor(128, 128, 0),   QColor(192, 192, 192),
    QColor(128, 128, 128), QColor(0, 0, 255),     QColor(0, 255, 0),     QColor(0, 255, 255),
    QColor(255, 0, 0),     QColor(255, 0, 255),   QColor(255, 255, 0),   QColor(255, 255, 255),
};

Theme dark()
{
    Theme t;
    t.name = QStringLiteral("dark");
    t.background = QColor(12, 12, 12);
    t.writtenCell = QColor(); // same as the background
    t.text = QColor(204, 204, 204);
    t.inputText = QColor(242, 242, 242);
    t.prefix = {QColor(118, 118, 118), QColor(118, 118, 118), QColor(22, 198, 12), QColor(249, 241, 165), QColor(231, 72, 86), QColor(255, 255, 255),
                QColor(58, 150, 221)};
    t.criticalBackground = QColor(197, 15, 31);
    t.request = QColor(58, 150, 221);
    t.reply = t.text;
    t.replyError = QColor(231, 72, 86);
    t.broadcast = QColor(118, 118, 118);
    t.clientTags = {QColor(97, 214, 214), QColor(180, 0, 158), QColor(22, 198, 12), QColor(249, 241, 165), QColor(59, 120, 255), QColor(214, 214, 214)};
    t.palette = kCampbell;
    t.completionSub = QColor(59, 120, 255);
    t.completionCommand = QColor(231, 72, 86);
    t.completionEnum = QColor(180, 0, 158);
    t.completionHelp = QColor(118, 118, 118);
    t.completionSelectedText = QColor(242, 242, 242);
    t.completionSelectedBackground = QColor(0, 55, 218);
    t.selection = QColor(38, 79, 120);
    t.marker = QColor(0, 55, 218);
    t.filterBar = QColor(30, 30, 30);
    t.filterText = QColor(204, 204, 204);
    t.filterButton = QColor(45, 45, 45);
    t.filterBase = QColor(24, 24, 24);
    t.scrollTrack = QColor(23, 23, 23);
    t.scrollHandle = QColor(77, 77, 77);
    return t;
}

Theme original()
{
    // SC§1.4: the measured values, byte for byte; OBC's additions in the dark console variants.
    Theme t;
    t.name = QStringLiteral("original");
    t.background = QColor(0, 0, 0);
    t.writtenCell = QColor(192, 192, 192);
    t.text = QColor(0, 0, 0);
    t.inputText = QColor(0, 0, 0);
    t.prefix = {QColor(128, 128, 128), QColor(128, 128, 128), QColor(0, 128, 0), QColor(128, 128, 0), QColor(255, 0, 0), QColor(255, 255, 255),
                QColor(0, 0, 128)};
    t.criticalBackground = QColor(128, 0, 0);
    t.request = QColor(0, 0, 128);
    t.reply = t.text;
    t.replyError = QColor(255, 0, 0);
    t.broadcast = QColor(128, 128, 128);
    t.clientTags = {QColor(0, 128, 128), QColor(128, 0, 128), QColor(0, 128, 0), QColor(128, 128, 0), QColor(0, 0, 128), QColor(128, 128, 128)};
    t.palette = kClassic;
    t.completionSub = QColor(0, 0, 255);
    t.completionCommand = QColor(255, 0, 0);
    t.completionEnum = QColor(128, 0, 128);
    t.completionHelp = QColor(128, 128, 128);
    t.completionSelectedText = QColor(255, 255, 255);
    t.completionSelectedBackground = QColor(0, 0, 128);
    t.selection = QColor(255, 255, 255);
    t.marker = QColor(0, 0, 128);
    t.filterBar = QColor(224, 224, 224);
    t.filterText = QColor(0, 0, 0);
    t.filterButton = QColor(212, 212, 212);
    t.filterBase = QColor(255, 255, 255);
    t.scrollTrack = QColor(240, 240, 240);
    t.scrollHandle = QColor(192, 192, 192);
    return t;
}

} // namespace

Theme theme(const QString &name)
{
    const QString n = name.trimmed().toLower();
    if (n == QLatin1String("original") || n == QLatin1String("light"))
        return original();
    return dark();
}

Theme withTextBackground(Theme t, const QColor &grey)
{
    if (t.name != QLatin1String("original") || !grey.isValid())
        return t;
    const int v = std::max({150, grey.red(), grey.green(), grey.blue()});
    t.writtenCell = QColor(std::max(150, grey.red()), std::max(150, grey.green()), std::max(150, grey.blue()));
    Q_UNUSED(v);
    return t;
}

} // namespace obc::console
