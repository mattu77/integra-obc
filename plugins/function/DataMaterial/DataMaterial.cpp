// The DataMaterial reader (specs/plugins/datapool.md PDP§4) [D]: the value grammar
// `[AMBIENT r g b] [DIFFUSE r g b] [SPECULAR r g b] [EMISSION r g b] [ALPHA a]`, `COLOR r g b`
// (= DIFFUSE [I]) and `MATERIAL MATERIAL*<path|uuid>` (colours 0 … 255, alpha 0 … 100); with
// Advanced the keyword is implied by PropertyMode and the colour parsed per ColorFormat.
// Writes are the commands `MATERIAL*<K> SET r g b` (0 … 1), `MATERIAL SET <material>` and
// `ALPHA*ALPHA SET a` (SK-Q21: through CMND.post_command). Arrays (first-level children) are
// not handled.
#include "DataMaterialParams.h"

#include <DataKit.h>

#include <cstdlib>

using namespace obc::datakit;
using namespace obc::plugins::DataMaterial;

namespace {

std::string upper(std::string s) { return convertCase(s, 2); }

class DataMaterial : public Reader<DataMaterial>
{
public:
    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_CONTAINER_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataMaterial.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER;
        s.enginesListed = EnginesListed;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMaterial::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        const obc::Params p = ctx.params();
        const OBCNode t = target(ctx);
        if (!t.h)
            return;
        std::string text = std::string(p.str(P_Prefix)) + trim(value);
        if (p.b(P_Advanced)) {
            static const char *const modes[] = {"COLOR", "AMBIENT", "DIFFUSE", "SPECULAR", "EMISSION", "ALPHA", "MATERIAL"};
            const long m = p.i(P_PropertyMode);
            const std::string key = modes[m >= 0 && m < 7 ? m : 0];
            text = key + " " + (key == "ALPHA" || key == "MATERIAL" ? trim(value) : colour(trim(value), int(p.i(P_ColorFormat))));
        }
        const std::vector<std::string> w = split(text, " ");
        std::vector<std::string> words;
        for (const std::string &x : w)
            if (!x.empty())
                words.push_back(x);
        for (size_t i = 0; i < words.size();) {
            const std::string k = upper(words[i]);
            if ((k == "AMBIENT" || k == "DIFFUSE" || k == "SPECULAR" || k == "EMISSION" || k == "COLOR") && i + 3 < words.size() + 0) {
                double c[3] = {0, 0, 0};
                for (int j = 0; j < 3; ++j)
                    parseNumber(words[i + 1 + size_t(j)], &c[j]);
                const std::string rgb = fixed(c[0] / 255.0, 6) + " " + fixed(c[1] / 255.0, 6) + " " + fixed(c[2] / 255.0, 6);
                setProperty(ctx, t, "MATERIAL*" + (k == "COLOR" ? std::string("DIFFUSE") : k), rgb);
                i += 4;
            } else if (k == "ALPHA" && i + 1 < words.size()) {
                setProperty(ctx, t, "ALPHA*ALPHA", words[i + 1]);
                i += 2;
            } else if (k == "MATERIAL" && i + 1 < words.size()) {
                setProperty(ctx, t, "MATERIAL", words[i + 1]);
                i += 2;
            } else {
                ++i;
            }
        }
    }

private:
    // ColorFormat → "r g b" in 0 … 255.
    static std::string colour(const std::string &v, int format)
    {
        auto hex = [&](size_t at) { return v.size() >= at + 2 ? double(std::strtol(v.substr(at, 2).c_str(), nullptr, 16)) : 0.0; };
        std::string_view s = v;
        double n[4] = {0, 0, 0, 0};
        int count = 0;
        while (count < 4 && nextNumber(s, &n[count]))
            ++count;
        double r = 0, g = 0, b = 0;
        switch (format) {
        case 1: case 6: r = n[0] * 255; g = n[1] * 255; b = n[2] * 255; break;          // floats 0 … 1
        case 2: r = hex(0); g = hex(2); b = hex(4); break;                                // RGBA hex
        case 3: r = hex(2); g = hex(4); b = hex(6); break;                                // ARGB hex
        case 4: r = hex(0); g = hex(2); b = hex(4); break;                                // RGB hex
        case 7: r = n[1]; g = n[2]; b = n[3]; break;                                      // A R G B int
        case 8: r = n[1] * 255; g = n[2] * 255; b = n[3] * 255; break;                    // A R G B float
        default: r = n[0]; g = n[1]; b = n[2]; break;                                     // ints
        }
        return fixed(r, 3) + " " + fixed(g, 3) + " " + fixed(b, 3);
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamaterial", OBC_VERSION(1, 0, 0), "DataMaterial (a data field into the material)", DataMaterial)
