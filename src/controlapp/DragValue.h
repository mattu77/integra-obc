// Drag to change a number (like OBC Editor's fields, ui/property-editors.md §1.4):
// press in a spin box and move — right / up raises, left / down lowers — one step per
// 4 px (1, Ctrl 0.1, Shift+Ctrl 0.01, Alt 10, Shift+Alt 100; whole steps for integer
// boxes). Each step sets the value, so valueChanged() (and a live edit) follows the
// drag. A click without moving still places the text cursor for typing.
#pragma once

class QAbstractSpinBox;
class QSpinBox;
class QString;
class QWidget;

namespace obc::control {

void enableDragValue(QAbstractSpinBox *box);
// Every spin box under `root`.
void enableDragValues(QWidget *root);
// A unit after the value of `box` that follows it: " column" for 1, " columns" else.
void setCountSuffix(QSpinBox *box, const QString &one, const QString &many);

} // namespace obc::control
