// DataTexture (specs/plugins/b4j.md PB4J§8): the value is a list of `KEYWORD value…` items separated by
// white space (`POSX 1 ROTZ 5` applies both), keywords case-insensitive, applied to the target's
// existing classic texture (none: nothing; `POSX` creates no texture) [V]:
//   POSX / POSY f → TEXTURE*POSITION x / y; ROTX / ROTY / ROTZ f → ROTATION; SCAX / SCAY f → SCALING;
//   MAPT 1 2 3 4 → MAPPING LINEAR VERTEX SPHERE SPHERIC; WRAP 10496 / 10497 → CLAMP / REPEAT, another
//   number stored raw; ENVT 3042 / 8449 / 8448 → BLEND / DECAL / MODULATE; QUAL 1 … 4 → PIXEL LINEAR
//   MIPMAP SHARPEN; EFFT 0 / 1 → effect BLUR / MOSAIC; EFFV f → EFFECT_VALUE; BLEN f → blend f·100 [V].
//   The value is atof of the next token (`POSX abc` → 0); a keyword without one does nothing [V].
//   COLO / IMGS / DRAW: no readable change in the engine [?], their arguments are skipped.
//   TEXT / SETI IMAGE*<name>: the texture image (TEXT may create the texture [D]); a name that does
//   not resolve changes nothing [V]. An unknown word is skipped (the scan is bounded by the tokens).
#include "DataTextureParams.h"

#include <DataKit.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataTexture;

namespace {

std::vector<std::string> tokens(std::string_view s)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size() && out.size() < 4096) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
            ++i;
        const size_t a = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])))
            ++i;
        if (i > a)
            out.emplace_back(s.substr(a, i - a));
    }
    return out;
}

class DataTexture : public FieldReader<DataTexture>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataTexture.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataTexture::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const OBCNode t = target(ctx, P_IsOther);
        if (!t.h)
            return;
        const bool hasTexture = query(ctx, t, "TEXTURE*IMAGE").has_value();
        const std::vector<std::string> w = tokens(value);
        auto set = [&](const char *path, const std::string &v) {
            if (hasTexture)
                command(ctx, t, path, "SET " + v);
        };
        auto f = [&](size_t i) { return floatText(float(leadingNumber(w[i]))); };
        auto n = [&](size_t i) { return long(leadingNumber(w[i])); };
        for (size_t i = 0; i < w.size(); ++i) {
            const std::string k = convertCase(w[i], 2);
            const bool arg = i + 1 < w.size();
            static const char *const vector[] = {"POSX", "POSY", "ROTX", "ROTY", "ROTZ", "SCAX", "SCAY"};
            static const char *const vectorPath[] = {"TEXTURE*POSITION*X", "TEXTURE*POSITION*Y", "TEXTURE*ROTATION*X", "TEXTURE*ROTATION*Y",
                                                     "TEXTURE*ROTATION*Z", "TEXTURE*SCALING*X",  "TEXTURE*SCALING*Y"};
            bool done = false;
            for (size_t v = 0; v < 7 && !done; ++v)
                if (k == vector[v]) {
                    done = true;
                    if (arg)
                        set(vectorPath[v], f(++i));
                }
            if (done)
                continue;
            if (k == "MAPT" || k == "WRAP" || k == "ENVT" || k == "QUAL" || k == "EFFT" || k == "EFFV" || k == "BLEN" || k == "COLO") {
                if (!arg)
                    continue;
                ++i;
                const long x = n(i);
                if (k == "MAPT") {
                    static const char *const m[] = {"LINEAR", "VERTEX", "SPHERE", "SPHERIC"};
                    if (x >= 1 && x <= 4)
                        set("TEXTURE*MAPPING", m[x - 1]);
                } else if (k == "WRAP") {
                    set("TEXTURE*WRAP", x == 10496 ? "CLAMP" : x == 10497 ? "REPEAT" : std::to_string(x)); // another number: raw [V]
                } else if (k == "ENVT") {
                    if (x == 3042 || x == 8449 || x == 8448)
                        set("TEXTURE*ENVIRONMENT", x == 3042 ? "BLEND" : x == 8449 ? "DECAL" : "MODULATE");
                } else if (k == "QUAL") {
                    static const char *const q[] = {"PIXEL", "LINEAR", "MIPMAP", "SHARPEN"};
                    if (x >= 1 && x <= 4)
                        set("TEXTURE*QUALITY", q[x - 1]);
                } else if (k == "EFFT") {
                    if (x == 0 || x == 1)
                        set("TEXTURE*EFFECT_TYPE", x == 0 ? "BLUR" : "MOSAIC");
                } else if (k == "EFFV") {
                    set("TEXTURE*EFFECT_VALUE", f(i));
                } else if (k == "BLEN") {
                    set("TEXTURE*BLEND_VALUE", floatText(float(leadingNumber(w[i]) * 100.0)));
                } // COLO: colour depth, no readable change [?]
            } else if (k == "IMGS") {
                i += std::min<size_t>(2, w.size() - 1 - i); // image size [?]
            } else if (k == "DRAW") {
                i += std::min<size_t>(3, w.size() - 1 - i); // texture coordinate scale / bias [?]
            } else if (k == "TEXT" || k == "SETI") {
                if (!arg)
                    continue;
                const std::string image = w[++i];
                if (k == "TEXT" && !hasTexture)
                    command(ctx, t, "IMAGE", "SET " + image); // [D] creates the texture
                else
                    set("TEXTURE*IMAGE", image);
            }
        }
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datatexture", OBC_VERSION(1, 0, 0), "DataTexture (a data field of texture commands)", DataTexture)
