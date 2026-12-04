// DataMaterialTable (specs/plugins/b4j.md PB4J§12): the scene plugin that holds the material rows of
// DataMaterialIndex — 256 rows of enlighted, ambient, diffuse, specular, emission and shininess, white
// / 0.2 by default [V]. A row is edited by `index SET i` (the row's values appear in the colour
// parameters) and then the colour / shininess SETs (stored into row i); read back per index [V].
// LocalTable 1: the scene's own table (per scene location); 0: one table shared by every scene of the process [I: the
// probes used LocalTable 1]. `container` copies that container's classic material into the current
// row [D]. `save` / `load` / `filename` / `AutoLoad` (a .dmt file) are stored but not built [D,
// PB4J-Q3]; the reader block is stored, its field is subscribed and inert [D].
// PB4K§11: the rows are stored in the hidden `data` (256 lines `i  enl amb dif spe emi f shin`, colours
// `%x` of rrggbbaa, shininess `%g`; `f` 1 for untouched rows, 100 for rows written through the
// parameters [V; meaning ?]) and restored from it at load. An untouched row is ambient / emission
// black, diffuse white, specular grey 7f7f7f [V]; switching LocalTable writes the parameters into the
// current row of the selected table (the keep scene's row 0 [V, I]).
#include "DataMaterialTableParams.h"

#include <DataKit.h>

#include <algorithm>
#include <array>
#include <obc/charconv.hpp>

#include <charconv>
#include <cmath>
#include <map>
#include <string>
#include <vector>

using namespace obc::datakit;
using namespace obc::plugins::DataMaterialTable;

namespace {

struct Row {
    bool enlighted = true;
    std::array<std::array<int, 4>, 4> colors{{{0, 0, 0, 255}, {255, 255, 255, 255}, {127, 127, 127, 255}, {0, 0, 0, 255}}};
    double shininess = 0.2;
    int flag = 1; // PB4K§11: 100 once written through the parameters [V; meaning ?]
};
using Table = std::array<Row, 256>;

Table &sharedTable()
{
    static Table t; // process-wide (LocalTable 0) [I]
    return t;
}

constexpr uint32_t kColors[4] = {P_ambient, P_diffuse, P_specular, P_emission};

class DataMaterialTable : public FieldReader<DataMaterialTable>
{
public:
    static constexpr uint32_t kFieldName = P_FieldName;
    static constexpr bool kReapply = false;

    static obc::ClassSpec spec()
    {
        obc::ClassSpec s;
        s.kind = OBC_KIND_SCENE_FUNCTION;
        s.name = Name;
        s.displayName = DisplayName;
        s.folder = Folder;
        s.icon = "icons/DataMaterialTable.svg";
        s.flags = OBC_CLASS_SINGLE_PER_OWNER | OBC_CLASS_OWN_INFO;
        s.enginesListed = EnginesListed;
        s.info = Info;
        return s;
    }
    static const obc::ParamList &params() { return obc::plugins::DataMaterialTable::params(); }

    void apply(obc::Context &, std::string_view) {} // [D] the reader block of the table: inert

    void loaded(obc::Context &ctx)
    {
        const obc::Params p = ctx.params();
        if (p.str(P_data).empty())
            store(ctx);
        else
            restore(table(ctx, p), p.str(P_data));
    }

    void changed(obc::Context &ctx, uint32_t index)
    {
        if (m_loading || m_storing)
            return;
        const obc::Params p = ctx.params();
        if (index == P_data) { // a client SET of the stored rows
            restore(table(ctx, p), p.str(P_data));
            return;
        }
        Row &row = table(ctx, p)[size_t(std::clamp(p.i(P_index), 0L, 255L))];
        if (index == P_index) {
            load(ctx, row);
            return;
        }
        if (index == P_LocalTable) {
            row.enlighted = p.b(P_enlighted);
            for (size_t k = 0; k < 4; ++k) {
                const OBCColor c = p.color(kColors[k]);
                const float v[4] = {c.r, c.g, c.b, c.a};
                for (size_t i = 0; i < 4; ++i)
                    row.colors[k][i] = byteOf(v[i]);
            }
            row.shininess = p.f(P_shininess);
            row.flag = 100;
            store(ctx);
            return;
        }
        if (index == P_enlighted) {
            row.enlighted = p.b(P_enlighted);
        } else if (index == P_shininess) {
            row.shininess = p.f(P_shininess);
        } else if (index == P_container) {
            copyFrom(ctx, ctx.containerParam(P_container), row);
            load(ctx, row);
        } else {
            static const char *const names[4] = {"ambient", "diffuse", "specular", "emission"};
            for (size_t k = 0; k < 4; ++k)
                if (index == kColors[k]) {
                    // The stored value as the interpreter answers it (0 … 1), else the host's.
                    const OBCColor c = p.color(index);
                    std::vector<double> v{c.r, c.g, c.b, c.a};
                    std::string reply;
                    if (executeCommand(ctx, std::string("THIS_SCENE*FUNCTION*DataMaterialTable*") + names[k] + " GET", &reply) && !isError(reply))
                        v = leadingNumbers(reply);
                    for (size_t i = 0; i < 4; ++i)
                        row.colors[k][i] = byteOf(float(i < v.size() ? v[i] : 1.0));
                }
        }
        if (index == P_enlighted || index == P_shininess || index == P_container || index == P_ambient || index == P_diffuse || index == P_specular
            || index == P_emission) {
            row.flag = 100;
            store(ctx);
        }
    }

private:
    // PB4K§11: the table as the hidden `data` text.
    void store(obc::Context &ctx)
    {
        const Table &t = table(ctx, ctx.params());
        std::string out;
        char hex[16];
        for (size_t i = 0; i < t.size(); ++i) {
            const Row &r = t[i];
            out += std::to_string(i) + "  " + (r.enlighted ? "1" : "0");
            for (const auto &c : r.colors) {
                const uint32_t packed = (uint32_t(c[0]) << 24) | (uint32_t(c[1]) << 16) | (uint32_t(c[2]) << 8) | uint32_t(c[3]);
                const auto res = std::to_chars(hex, hex + sizeof hex, packed, 16);
                out += ' ';
                out.append(hex, res.ptr);
            }
            out += ' ' + std::to_string(r.flag) + ' ' + general(r.shininess, 6) + '\n';
        }
        m_storing = true;
        ctx.setParamText(P_data, out);
        m_storing = false;
    }
    static void restore(Table &t, std::string_view data)
    {
        for (const std::string &line : split(data, "\n")) {
            std::string_view s = line;
            double v[8];
            size_t n = 0;
            for (; n < 8; ++n) {
                while (!s.empty() && s.front() == ' ')
                    s.remove_prefix(1);
                if (s.empty())
                    break;
                const size_t end = std::min(s.find(' '), s.size());
                const std::string_view tok = s.substr(0, end);
                s.remove_prefix(end);
                if (n >= 2 && n <= 5) {
                    uint32_t x = 0;
                    if (obc::from_chars(tok.data(), tok.data() + tok.size(), x, 16).ec != std::errc())
                        break;
                    v[n] = double(x);
                } else if (!parseNumber(tok, &v[n])) {
                    break;
                }
            }
            if (n < 8 || v[0] < 0 || v[0] > 255)
                continue;
            Row &r = t[size_t(v[0])];
            r.enlighted = v[1] != 0;
            for (size_t k = 0; k < 4; ++k) {
                const uint32_t x = uint32_t(v[2 + k]);
                r.colors[k] = {int(x >> 24), int((x >> 16) & 0xff), int((x >> 8) & 0xff), int(x & 0xff)};
            }
            r.flag = int(v[6]);
            r.shininess = v[7];
        }
    }

    static int byteOf(float c) { return std::clamp(int(std::lround(double(c) * 255.0)), 0, 255); }

    // The scene's own table, kept per scene location (`THIS_SCENE*NAME GET`) so that it survives a
    // rebuild of the host's instances (the interpreter's mirror); without an interpreter the instance's.
    Table &table(obc::Context &ctx, const obc::Params &p)
    {
        if (!p.b(P_LocalTable))
            return sharedTable();
        static std::map<std::string, Table> perScene;
        std::string scene;
        if (executeCommand(ctx, "THIS_SCENE*NAME GET", &scene) && !isError(scene) && !scene.empty())
            return perScene[scene];
        return m_local;
    }

    // The row's values into the parameters, as client SETs (so that they are stored), without
    // storing them back into the row.
    void load(obc::Context &ctx, const Row &row)
    {
        static const char *const names[4] = {"ambient", "diffuse", "specular", "emission"};
        m_loading = true;
        const std::string self = "THIS_SCENE*FUNCTION*DataMaterialTable*";
        executeCommand(ctx, self + "enlighted SET " + (row.enlighted ? "1" : "0"));
        for (size_t k = 0; k < 4; ++k) {
            const auto &c = row.colors[k];
            executeCommand(ctx, self + names[k] + " SET " + std::to_string(c[0]) + " " + std::to_string(c[1]) + " " + std::to_string(c[2]) + " " +
                                    std::to_string(c[3]));
        }
        executeCommand(ctx, self + "shininess SET " + general(row.shininess, 9));
        m_loading = false;
    }

    // [D] the container's classic material colours (0 … 1) and shininess (0 … 100) into the row.
    void copyFrom(obc::Context &ctx, OBCNode n, Row &row)
    {
        static const char *const slots[4] = {"MATERIAL*AMBIENT", "MATERIAL*DIFFUSE", "MATERIAL*SPECULAR", "MATERIAL*EMISSION"};
        if (!n.h)
            return;
        for (size_t k = 0; k < 4; ++k)
            if (const std::optional<std::string> v = query(ctx, n, slots[k])) {
                const std::vector<double> c = leadingNumbers(*v);
                for (size_t i = 0; i < 4 && i < c.size(); ++i)
                    row.colors[k][i] = std::clamp(int(std::lround(c[i] * 255.0)), 0, 255);
            }
        if (const std::optional<std::string> s = query(ctx, n, "MATERIAL*SHININESS"))
            row.shininess = std::clamp(leadingNumber(*s) / 100.0, 0.0, 1.0);
    }

    Table m_local;
    bool m_loading = false;
    bool m_storing = false;
};

} // namespace

OBC_PLUGIN_MODULE("org.integra.obc.datamaterialtable", OBC_VERSION(1, 0, 0), "DataMaterialTable (the material rows of DataMaterialIndex)", DataMaterialTable)
