// Loading and saving scenes through the AssetStore (persistence.md NP§n):
// SCENE LOAD / RELOAD / SAVE / SAVE_AS, locks (DATABASE …), archives and
// file import. All answer asynchronously when the store is the hub.
#pragma once

#include "Commands.h"

namespace obc::native::persist {

Reply load(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *async);
Reply reload(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *async);
Reply save(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *async);
Reply saveAs(Commands &cmd, ParsedCommand &c, Interpreter::Outcome *async);
// The units of a save (NP§2.1) from the live scene.
codec::AssetItem buildItem(Commands &cmd, Scene &s, QStringList *notSaved);
// uuid, name, folder and version of a scene from its asset item.
void applyIdentityTo(Scene &s, const codec::AssetItem &item);
// Every link-list index of the reference holders below `root` (S§3.4, NP§2.4) through `f`.
void remapReferences(codec::Element &root, const std::function<quint32(quint32)> &f);
// A new instance of a loaded scene in the client's scope (Interpreter::cloneScene).
Handle clone(Commands &cmd, Scene &source, QString *why);

} // namespace obc::native::persist
