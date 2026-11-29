// DataCamera (specs/plugins/b4j.md PB4J§6): the value scanned as `%d %f %f %f` = camera n, x, y, z
// (the integer scan stops at a dot: `1.7 4 5 6` → camera 1 at 0.7 4 5); at least two items converted,
// n in 1 … 16, missing coordinates 0; then `<scene>*CAMERA<n>*POSITION SET x y z` and, with
// SetCurrent, `CURRENT_CAMERA SET n` [V]. `Function` (Position, Target, None) made no difference in the
// measurements: every function writes the position [V; Target semantics D, PB4J-Q1].
#include "DataCameraParams.h"

#include <DataKit.h>

#include <cctype>
#include <string>

using namespace obc::datakit;
using namespace obc::plugins::DataCamera;

namespace {

// `%d`: optional white space, sign and decimal digits, consumed from `s`.
bool scanInt(std::string_view &s, long *out)
{
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        negative = s[i++] == '-';
    const size_t digits = i;
    long v = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && v < 100000000)
        v = v * 10 + (s[i++] - '0');
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
        ++i;
    if (i == digits)
        return false;
    *out = negative ? -v : v;
    s.remove_prefix(i);
    return true;
}

class DataCamera : public FieldReader<DataCamera>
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
        s.icon = "icons/DataCamera.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataCamera::params(); }

    void apply(obc::Context &ctx, std::string_view value)
    {
        long n = 0;
        double xyz[3] = {0, 0, 0};
        int items = 0;
        if (scanInt(value, &n)) {
            items = 1;
            for (int k = 0; k < 3 && scanNumber(value, &xyz[k]); ++k)
                ++items;
        }
        if (items < 2 || n < 1 || n > 16)
            return;
        const std::string cam = "THIS_SCENE*CAMERA" + std::to_string(n);
        executeCommand(ctx, cam + "*POSITION SET " + floatText(float(xyz[0])) + " " + floatText(float(xyz[1])) + " " + floatText(float(xyz[2])));
        if (ctx.params().b(P_SetCurrent))
            executeCommand(ctx, "THIS_SCENE*CURRENT_CAMERA SET " + std::to_string(n));
    }
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datacamera", OBC_VERSION(1, 0, 0), "DataCamera (a data field into a scene camera)", DataCamera)
