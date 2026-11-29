#include "GfxPorts.h"

namespace obc::program {

QString gfxPortRewrite(const QString &command, int n)
{
    // The command text may carry a leading '@' (meta) before the location: kept in front.
    qsizetype at = 0;
    while (at < command.size() && command[at] == u'@')
        ++at;
    const QString head = command.left(at);
    const QString text = command.mid(at);
    const QString gfx = QStringLiteral("GFX*%1").arg(n);
    struct Row {
        const char *prefix;
        const char *to; // nullptr: unchanged
    };
    // GFX§4.3, in this order.
    static const Row rows[] = {
        {"RENDERER*UPDATE", nullptr},
        {"RENDERER*MIDDLE_LAYER", "RENDERER*MAIN_LAYER*"},
        {"RENDERER*MAIN_LAYER", "RENDERER*MAIN_LAYER*"},
        {"RENDERER*FRONT_LAYER", nullptr},
        {"RENDERER*BACK_LAYER", nullptr},
        {"RENDERER", "RENDERER*"},
        {"REND", "RENDERER*"},
        {"MAIN_SCENE", "MAIN_SCENE*"},
    };
    for (const Row &r : rows) {
        if (!text.startsWith(QLatin1String(r.prefix)))
            continue;
        if (!r.to)
            return command;
        return head + QLatin1String(r.to) + gfx + text.mid(qsizetype(qstrlen(r.prefix)));
    }
    return command;
}

} // namespace obc::program
