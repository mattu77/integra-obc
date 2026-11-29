// The console window's colours (specs/native/split/console.md SC§2.3): one
// table per theme — `dark` (the default: a real dark terminal, the original's
// green [I] / red [E] prefix hues in their light console variants) and
// `original` (the measured silver scheme of SC§1.4; `light` is its alias).
// Nothing else in the window names a colour.
#pragma once

#include <QColor>
#include <QString>

#include <array>

namespace obc::console {

struct Theme {
    QString name;
    QColor background;      // the whole window (dark) / the area outside written text (original)
    QColor writtenCell;     // background of written cells (original: silver); invalid = same as background
    QColor text;            // message text after `: `
    QColor inputText;       // input line and prompt
    std::array<QColor, 7> prefix; // per Level: trace, debug, info, warning, error, critical, command
    QColor criticalBackground;    // critical: white on red
    QColor request;         // command request lines (`GUI: receive`, `--->`)
    QColor reply;           // reply lines
    QColor replyError;      // an ERROR reply
    QColor broadcast;       // `GUI:  command <0 …>`, `<~~`
    std::array<QColor, 6> clientTags;
    std::array<QColor, 16> palette; // the 16-colour console palette for script Println (index 1 blue, 2 green, 4 red, 8 light)
    QColor completionSub, completionCommand, completionEnum, completionHelp, completionSelectedText, completionSelectedBackground;
    QColor selection;       // mouse selection background
    QColor marker;          // "▼ n new lines" marker background
    QColor filterBar;       // the filter bar's background
    QColor filterText, filterButton, filterBase; // its labels, buttons / combo boxes, the Find field
    QColor scrollTrack, scrollHandle; // the vertical scroll bar
};

// `dark` (default), `original` (`light` = alias); unknown names give `dark`.
Theme theme(const QString &name);
// SC§2.3: `console.textBackground` may darken the original's written-cell grey, not below 150.
Theme withTextBackground(Theme t, const QColor &grey);

} // namespace obc::console
