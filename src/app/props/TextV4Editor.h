// The editor of a V4 text (specs/render/text-v4.md TV§10; ui/property-editors.md §7.1): the
// sections of the original's text editor in their order, with the controls of the milestones
// OBC implements. Every row is a field of props::textV4Fields() — a GET to show it, a SET in
// one undo step to change it. Built on an EditorForm alone, so that a test can build the form.
#pragma once

#include "EditorForm.h"

namespace obc::ui {

void buildTextV4Editor(EditorForm *f);

} // namespace obc::ui
