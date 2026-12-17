// The Classic Text Editor's form (specs/render/text-effects.md TE§9; ui/property-editors.md
// P§10.2): the text and its font on top, then the tabs Basic, Orientation, Shadow and Special.
// Every row is a field of props::classicTextFields() — a GET to show it, a SET in one undo
// step to change it. Built on an EditorForm alone, so that a test can build the same form.
#pragma once

#include "EditorForm.h"

namespace obc::ui {

// Font drop field of the text editors (V4: FONT_FACE → `EDITOR*FONT_FACE SET`, classic:
// FONT → `FONT SET`, `DROP_SHADOW*FONT SET`; scene-tree-commands.md MA-1/MA-2). The slot shows
// the current value with the asset's thumbnail, else a font icon.
AssetSlot *addFontSlot(EditorForm *f, const QString &key, AssetSlot::Accept accept, const QString &label = {});
// The same binding for a slot the caller places in a row of its own.
void bindFontSlot(EditorForm *f, AssetSlot *slot, const QString &key);

// The tabs of buildClassicTextEditor(…, true), in order.
enum class ClassicTextTab { Basic, Orientation, Shadow, Special };

// `effects`: the scene is drawn by the classic pipeline (V3), which draws what the tabs set.
// Without it (a classic text in a V4 scene) the form is the text, its font, the orientation,
// the spacing and the text box, without tabs.
void buildClassicTextEditor(EditorForm *f, bool effects);

} // namespace obc::ui
