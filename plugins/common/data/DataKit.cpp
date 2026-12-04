#include "DataKit.h"

#include <algorithm>
#include <obc/charconv.hpp>

#include <charconv>
#include <cctype>
#include <cmath>
#include <cstring>

namespace obc::datakit {

namespace {

std::string upper(std::string_view s)
{
    std::string o(s);
    for (char &c : o)
        c = char(std::toupper(static_cast<unsigned char>(c)));
    return o;
}

int axisOf(std::string_view c)
{
    if (c == "X")
        return 0;
    if (c == "Y")
        return 1;
    if (c == "Z")
        return 2;
    return -1;
}

double &comp(OBCVec3 &v, int k) { return k == 0 ? v.x : (k == 1 ? v.y : v.z); }

} // namespace

bool nextNumber(std::string_view &s, double *out)
{
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    if (i < s.size() && s[i] == '+')
        ++i;
    double v = 0;
    const auto r = obc::from_chars(s.data() + i, s.data() + s.size(), v, std::chars_format::general);
    if (r.ec != std::errc())
        return false;
    *out = v;
    s.remove_prefix(size_t(r.ptr - s.data()));
    return true;
}

namespace {

std::vector<double> numbers(std::string_view s)
{
    std::vector<double> out;
    double v = 0;
    while (nextNumber(s, &v))
        out.push_back(v);
    return out;
}

const obc::Host &host() { return obc::Host::get(); }

} // namespace

OBCNode target(const obc::Context &ctx)
{
    const obc::Params p = ctx.params();
    OBCNode n = ctx.self();
    if (!p.b(R_IsOther))
        return n;
    const long which = p.i(R_WhichOther);
    if (which == 3)
        return ctx.containerParam(R_RemoteContainer);
    for (long k = 0; k <= which && n.h; ++k)
        n = ctx.parent(n);
    return n;
}

double mapValue(double v, double dmin, double dmax, double vmin, double vmax, bool clamp)
{
    if (clamp)
        v = std::clamp(v, std::min(dmin, dmax), std::max(dmin, dmax));
    if (dmax == dmin)
        return vmin;
    return vmin + (v - dmin) * (vmax - vmin) / (dmax - dmin);
}

bool parseNumber(std::string_view s, double *out) { return nextNumber(s, out); }

std::string fixed(double v, int digits)
{
    char buf[400];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, std::clamp(digits, 0, 30));
    return r.ec == std::errc() ? std::string(buf, size_t(r.ptr - buf)) : std::string("0");
}

std::string general(double v, int digits)
{
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, std::clamp(digits, 1, 17));
    return r.ec == std::errc() ? std::string(buf, size_t(r.ptr - buf)) : std::string("0");
}

std::string trim(std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return std::string(s.substr(a, b - a));
}

std::vector<std::string> split(std::string_view s, std::string_view delimiter)
{
    std::vector<std::string> out;
    if (delimiter.empty()) {
        out.emplace_back(s);
        return out;
    }
    size_t from = 0;
    for (;;) {
        const size_t at = s.find(delimiter, from);
        if (at == std::string_view::npos) {
            out.emplace_back(s.substr(from));
            return out;
        }
        out.emplace_back(s.substr(from, at - from));
        from = at + delimiter.size();
    }
}

std::string convertCase(std::string_view s, int mode)
{
    std::string o(s);
    bool start = true;
    for (char &c : o) {
        const unsigned char u = static_cast<unsigned char>(c);
        switch (mode) {
        case 1: c = char(std::tolower(u)); break;
        case 2: c = char(std::toupper(u)); break;
        case 3:
            c = char(start ? std::toupper(u) : std::tolower(u));
            start = std::isspace(u) != 0;
            break;
        case 4:
            c = char(start ? std::toupper(u) : std::tolower(u));
            if (std::isalnum(u))
                start = false;
            else if (u == '.' || u == '!' || u == '?')
                start = true;
            break;
        default: break;
        }
    }
    return o;
}

size_t utf8Length(std::string_view s)
{
    size_t n = 0;
    for (char c : s)
        n += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
    return n;
}

std::string utf8Slice(std::string_view s, size_t from, size_t to)
{
    size_t cp = 0, a = s.size(), b = s.size();
    for (size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) == 0x80)
            continue;
        if (cp == from && a == s.size())
            a = i;
        if (cp == to) {
            b = i;
            break;
        }
        ++cp;
    }
    return a < b ? std::string(s.substr(a, b - a)) : std::string();
}

std::string handleOf(OBCNode n) { return "#" + std::to_string(n.h); }

std::string handleOf(const obc::Context &ctx, OBCNode n)
{
    const std::string_view l = ctx.location(n);
    return l.empty() ? handleOf(n) : std::string(l);
}

bool executeCommand(const obc::Context &ctx, std::string_view command, std::string *reply)
{
    std::string local;
    return ctx.executeCommand(command, reply ? reply : &local) == OBC_OK;
}

bool isError(std::string_view reply) { return reply.substr(0, 7) == "ERROR <"; }

std::string errorReason(std::string_view reply)
{
    if (!isError(reply))
        return {};
    const size_t at = reply.find(" > : ");
    return at == std::string_view::npos ? std::string() : std::string(reply.substr(at + 5));
}

bool setProperty(const obc::Context &ctx, OBCNode n, std::string_view rawPath, std::string_view value)
{
    if (!n.h)
        return false;
    // An owning interpreter (the native mirror) takes the write as a command, so that it reaches the
    // scene itself (a reader notified from another scene, PC4C§10); its refusal falls back below.
    {
        std::string reply;
        if (executeCommand(ctx, handleOf(ctx, n) + "*" + trim(rawPath) + " SET " + std::string(value), &reply) && !isError(reply))
            return true;
    }
    const std::vector<std::string> p = split(trim(rawPath), "*");
    std::vector<std::string> P;
    for (const std::string &x : p)
        P.push_back(upper(x));
    const std::string head = P.empty() ? std::string() : P[0];
    if (head == "TRANSFORMATION" && P.size() >= 2) {
        uint32_t field = 0;
        if (P[1] == "POSITION")
            field = OBC_TF_POSITION;
        else if (P[1] == "ROTATION")
            field = OBC_TF_ROTATION;
        else if (P[1] == "SCALING")
            field = OBC_TF_SCALING;
        else if (P[1] == "CENTER")
            field = OBC_TF_CENTER;
        if (!field)
            return false;
        OBCTransform t = ctx.transform(n, field);
        OBCVec3 &v = field == OBC_TF_POSITION ? t.position : field == OBC_TF_ROTATION ? t.rotation : field == OBC_TF_SCALING ? t.scaling : t.center;
        const std::vector<double> nums = numbers(value);
        if (nums.empty())
            return false;
        if (P.size() >= 3) {
            const int k = axisOf(P[2]);
            if (k < 0)
                return false;
            comp(v, k) = nums[0];
        } else if (nums.size() == 1 && field == OBC_TF_SCALING) {
            v = {nums[0], nums[0], nums[0]};
        } else {
            for (size_t k = 0; k < 3 && k < nums.size(); ++k)
                comp(v, int(k)) = nums[k];
        }
        ctx.setTransform(n, field, t);
        return true;
    }
    if (head == "ACTIVE") {
        double v = 0;
        parseNumber(value, &v);
        ctx.setActive(n, v != 0);
        return true;
    }
    if (head == "ALPHA") {
        double v = 0;
        if (!parseNumber(value, &v))
            return false;
        OBCTransform t = ctx.transform(n, OBC_TF_ALPHA);
        t.alpha = std::clamp(v / 100.0, 0.0, 1.0);
        ctx.setTransform(n, OBC_TF_ALPHA, t);
        return true;
    }
    if (head == "GEOM" && P.size() >= 2) {
        const std::string &last = P.back();
        if (last == "TEXT" || last == "UTF8_TEXT") {
            ctx.setText(n, value);
            return true;
        }
        double v = 0;
        if (P.size() == 2 && parseNumber(value, &v)) {
            ctx.setGeometryParam(n, p[1], v);
            return true;
        }
        return false;
    }
    if (head == "FUNCTION" && P.size() == 3) {
        const OBCInstance i = ctx.functionInstance(n, p[1]);
        if (!i.h)
            return false;
        const OBCClass cls = host().scene().instance_class(ctx.raw(), i);
        const int32_t index = host().params().param_index(cls, obc::str(p[2]));
        if (index < 0)
            return false;
        double v = 0;
        if (parseNumber(value, &v) && ctx.setParamOf(i, uint32_t(index), v) == OBC_OK)
            return true;
        return ctx.setParamTextOf(i, uint32_t(index), value) == OBC_OK;
    }
    // Anything else through the scene's command interpreter, by name path.
    std::string names;
    for (OBCNode k = n; k.h; k = ctx.parent(k))
        names = "$" + std::string(ctx.name(k)) + names;
    std::string cmd = "THIS_SCENE*TREE*" + names + "*" + std::string(trim(rawPath)) + " SET " + std::string(value);
    return ctx.postCommand(cmd) == OBC_OK;
}

std::string getProperty(const obc::Context &ctx, OBCNode n, std::string_view rawPath)
{
    if (!n.h)
        return {};
    std::vector<std::string> P;
    for (const std::string &x : split(trim(rawPath), "*"))
        P.push_back(upper(x));
    if (P.empty())
        return {};
    if (P[0] == "TRANSFORMATION" && P.size() >= 2) {
        const OBCTransform t = ctx.transform(n, OBC_TF_POSITION | OBC_TF_ROTATION | OBC_TF_SCALING | OBC_TF_CENTER);
        const OBCVec3 v = P[1] == "POSITION" ? t.position : P[1] == "ROTATION" ? t.rotation : P[1] == "SCALING" ? t.scaling : t.center;
        if (P.size() >= 3) {
            const int k = axisOf(P[2]);
            return k < 0 ? std::string() : fixed(k == 0 ? v.x : (k == 1 ? v.y : v.z), 6);
        }
        return fixed(v.x, 6) + " " + fixed(v.y, 6) + " " + fixed(v.z, 6);
    }
    if (P[0] == "ACTIVE")
        return ctx.active(n) ? "1" : "0";
    if (P[0] == "GEOM" && (P.back() == "TEXT" || P.back() == "UTF8_TEXT"))
        return std::string(ctx.text(n));
    return {};
}

// --- B4i ----------------------------------------------------------------------------------------

const char *const kDayNames[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const char *const kMonthNames[12] = {"January", "February", "March",     "April",   "May",      "June",
                                     "July",    "August",   "September", "October", "November", "December"};

OBCNode target(const obc::Context &ctx, uint32_t isOther)
{
    const obc::Params p = ctx.params();
    OBCNode n = ctx.self();
    if (!p.b(isOther))
        return n;
    const long which = p.i(isOther + 1);
    if (which == 3)
        return ctx.containerParam(isOther + 2);
    for (long k = 0; k <= which && n.h; ++k)
        n = ctx.parent(n);
    return n;
}

double leadingNumber(std::string_view s)
{
    double v = 0;
    if (!parseNumber(s, &v) || !std::isfinite(v))
        return 0;
    return v;
}

std::string fixedAway(double v, int digits)
{
    digits = std::clamp(digits, 0, 15);
    const double scale = std::pow(10.0, digits);
    double r = std::round(v * scale) / scale; // std::round: half away from zero
    if (r == 0)
        r = 0; // never "-0"
    return fixed(r, digits);
}

void writeField(const obc::Context &ctx, std::string_view name, std::string_view value, bool global)
{
    const std::string f = trim(name);
    if (global && !f.empty())
        ctx.setField(f, value);
}

void registerField(const obc::Context &ctx, std::string_view name)
{
    if (name.empty())
        return;
    if (ctx.hasFieldRegistration()) { // DATA v3 (ABI 1.12): the field exists while the instance does
        ctx.registerField(name);
        return;
    }
    std::string_view v;
    if (!ctx.field(name, &v))
        ctx.setField(name, " ");
}

std::string substituteFields(const obc::Context &ctx, std::string_view text)
{
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        const size_t at = text.find("$(", i);
        const size_t end = at == std::string_view::npos ? at : text.find(')', at + 2);
        if (end == std::string_view::npos) {
            out.append(text.substr(i));
            break;
        }
        out.append(text.substr(i, at - i));
        std::string_view v;
        if (ctx.field(trim(text.substr(at + 2, end - at - 2)), &v))
            out.append(v);
        i = end + 1;
    }
    return out;
}

void runAction(const obc::Context &ctx, std::string_view text)
{
    const std::string expanded = substituteFields(ctx, text);
    for (const std::string &item : split(expanded, ";")) {
        const std::string t = trim(item);
        if (t.empty())
            continue;
        if (t.size() > 1 && t[0] == '0' && std::isspace(static_cast<unsigned char>(t[1])))
            ctx.postCommand(trim(std::string_view(t).substr(1)));
        else if (t.find('=') != std::string::npos)
            ctx.assign(t + ";");
    }
}

std::string sceneHandle(const obc::Context &ctx)
{
    // The owning interpreter resolves THIS_SCENE to `SCENE*#<handle>` and echoes the command it ran
    // in its refusal; a property no scene has is refused.
    std::string reply;
    if (!executeCommand(ctx, "THIS_SCENE*OBC_NO_SUCH_PROPERTY GET", &reply))
        return {};
    const size_t at = reply.find("SCENE*#");
    if (at == std::string::npos)
        return {};
    size_t end = at + 7;
    while (end < reply.size() && std::isdigit(static_cast<unsigned char>(reply[end])))
        ++end;
    return end > at + 7 ? reply.substr(at + 6, end - at - 6) : std::string();
}

namespace {

std::string actionVariable(const obc::Context &ctx, std::string_view name, std::string_view field, std::string_view value)
{
    const size_t slash = field.rfind('/');
    if (name == "CONTAINER")
        return handleOf(ctx, ctx.self());
    if (name == "CONTNAME")
        return std::string(ctx.name(ctx.self()));
    if (name == "SCENE" || name == "THIS_SCENE")
        return sceneHandle(ctx);
    if (name == "FIELD_NAME")
        return std::string(slash == std::string_view::npos ? field : field.substr(slash + 1));
    if (name == "FIELD_FULL_NAME")
        return std::string(field);
    if (name == "FIELD_DATA")
        return std::string(value);
    if (name == "PARENT_NAME") {
        if (slash == std::string_view::npos)
            return "DataPool";
        const std::string_view parent = field.substr(0, slash);
        const size_t up = parent.rfind('/');
        return std::string(up == std::string_view::npos ? parent : parent.substr(up + 1));
    }
    if (name == "INDEX")
        return "0";
    if (name == "DATA" || name == "CHILD")
        return {}; // no text geometry / child selection on the action container [V]
    std::string_view v;
    return ctx.field(name, &v) ? std::string(v) : std::string();
}

// `-?digits` followed by white space: the length of the prefix, 0 when there is none.
size_t numericPrefix(std::string_view t)
{
    size_t i = t.size() > 1 && t[0] == '-' ? 1 : 0;
    const size_t digits = i;
    while (i < t.size() && std::isdigit(static_cast<unsigned char>(t[i])))
        ++i;
    return i > digits && i < t.size() && std::isspace(static_cast<unsigned char>(t[i])) ? i : 0;
}

} // namespace

void runFieldAction(const obc::Context &ctx, std::string_view text, std::string_view field, std::string_view value)
{
    if (text.empty())
        return;
    // Re-entrancy guard (PB4K§15): the instances whose action is running on this thread.
    thread_local std::vector<uint64_t> running;
    const uint64_t self = ctx.instance().h;
    if (std::find(running.begin(), running.end(), self) != running.end() || running.size() > 32)
        return;
    std::string expanded;
    size_t i = 0;
    while (i < text.size()) {
        const size_t at = text.find("$(", i);
        const size_t end = at == std::string_view::npos ? at : text.find(')', at + 2);
        if (end == std::string_view::npos) {
            expanded.append(text.substr(i));
            break;
        }
        expanded.append(text.substr(i, at - i));
        expanded += actionVariable(ctx, trim(text.substr(at + 2, end - at - 2)), field, value);
        i = end + 1;
    }
    running.push_back(self);
    for (const std::string &item : split(expanded, ";")) {
        const std::string t = trim(item);
        if (t.empty())
            continue;
        if (const size_t n = numericPrefix(t)) {
            if (t.compare(0, n, "0") == 0) {
                const std::string command = trim(std::string_view(t).substr(n));
                if (!executeCommand(ctx, command)) // synchronous: visible to the next command [V]
                    ctx.postCommand(command);
            }
            continue; // `1 `, `2 `, `-1 `: nothing [V]
        }
        const size_t eq = t.find('=');
        if (eq != std::string::npos && eq > 0)
            ctx.assign(trim(std::string_view(t).substr(0, eq)) + "=" + trim(std::string_view(t).substr(eq + 1)) + ";");
    }
    running.pop_back();
}

namespace {

// "a-b" (1-based, inclusive) → [a-1, b); "a" → [a-1, a).
bool range(std::string_view r, size_t *from, size_t *to)
{
    const std::vector<std::string> ab = split(trim(r), "-");
    double a = 0, b = 0;
    if (ab.empty() || !parseNumber(ab[0], &a))
        return false;
    if (ab.size() < 2 || !parseNumber(ab[1], &b))
        b = a;
    if (a < 1 || b < a)
        return false;
    *from = size_t(a) - 1;
    *to = size_t(b);
    return true;
}

} // namespace

std::string trimValue(std::string v, const TrimOptions &o)
{
    if (o.removeUntil) {
        const size_t at = o.until.empty() ? std::string::npos : v.find(o.until);
        if (at != std::string::npos)
            v.erase(0, at + o.until.size());
    }
    if (o.removeFrom) {
        const size_t at = o.from.empty() ? std::string::npos : v.find(o.from);
        if (at != std::string::npos)
            v.erase(at);
    }
    if (o.chooseEntry) {
        const std::vector<std::string> parts = split(v, o.delimiter);
        const long n = o.number;
        if (parts.size() < 2) {
            if (o.empty)
                v.clear();
        } else if (n >= 1 && size_t(n) <= parts.size())
            v = parts[size_t(n) - 1];
        else if (n <= -1 && size_t(-n) <= parts.size())
            v = parts[parts.size() - size_t(-n)];
        else
            v.clear();
    }
    size_t a = 0, b = 0;
    if (o.chooseBytes && range(o.range, &a, &b))
        v = utf8Slice(v, a, b);
    if (o.chooseLines && range(o.linesRange, &a, &b)) {
        const std::vector<std::string> lines = split(v, "\n");
        std::string out;
        for (size_t i = a; i < b && i < lines.size(); ++i)
            out += (out.empty() ? "" : "\n") + lines[i];
        v = out;
    }
    return v;
}

int64_t floorDiv(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0)) ? 1 : 0); }

// H. Hinnant's days_from_civil / civil_from_days.
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = floorDiv(y, 400);
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}

void civilFromDays(int64_t z, int64_t *y, unsigned *m, unsigned *d)
{
    z += 719468;
    const int64_t era = floorDiv(z, 146097);
    const unsigned doe = unsigned(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = int64_t(yoe) + era * 400 + (*m <= 2);
}

int localOffset(const obc::Context &ctx, int64_t utcSeconds)
{
    OBCLocalTime lt{};
    return ctx.localTime(utcSeconds * 1000000000ll, "", &lt) ? lt.utc_offset : 0;
}

int64_t localToUtc(const obc::Context &ctx, int64_t wallSeconds)
{
    int64_t t = wallSeconds - localOffset(ctx, wallSeconds);
    return wallSeconds - localOffset(ctx, t); // again at the instant itself (a DST change in between)
}

std::string two(long long v, bool pad)
{
    std::string s = std::to_string(v < 0 ? -v : v);
    if (pad && s.size() < 2)
        s.insert(0, 1, '0');
    return v < 0 ? "-" + s : s;
}

// --- B4j ----------------------------------------------------------------------------------------

bool scanNumber(std::string_view &s, double *out)
{
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        negative = s[i] == '-';
        ++i;
    }
    auto startsWith = [&](size_t at, const char *word) {
        const size_t n = std::strlen(word);
        if (at + n > s.size())
            return false;
        for (size_t k = 0; k < n; ++k)
            if (std::tolower(static_cast<unsigned char>(s[at + k])) != word[k])
                return false;
        return true;
    };
    double v = 0;
    size_t end = i;
    if (startsWith(i, "infinity") || startsWith(i, "inf")) {
        v = HUGE_VAL;
        end = i + (startsWith(i, "infinity") ? 8 : 3);
    } else if (startsWith(i, "nan")) {
        v = std::nan("");
        end = i + 3;
    } else if (i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        const auto r = obc::from_chars(s.data() + i + 2, s.data() + s.size(), v, std::chars_format::hex);
        if (r.ec == std::errc() && s.substr(i + 2, 1).find_first_of("+-") == std::string_view::npos)
            end = size_t(r.ptr - s.data());
        else { // "0x" without hex digits: strtod reads the 0
            v = 0;
            end = i + 1;
        }
    } else {
        if (i < s.size() && (s[i] == '+' || s[i] == '-'))
            return false;
        const auto r = obc::from_chars(s.data() + i, s.data() + s.size(), v, std::chars_format::general);
        if (r.ec != std::errc() && r.ec != std::errc::result_out_of_range)
            return false;
        end = size_t(r.ptr - s.data());
    }
    *out = negative ? -v : v;
    s.remove_prefix(end);
    return true;
}

std::vector<double> leadingNumbers(std::string_view s)
{
    std::vector<double> out;
    double v = 0;
    while (out.size() < 64 && scanNumber(s, &v))
        out.push_back(v);
    return out;
}

float mapSingle(double x, double dmin, double dmax, double vmin, double vmax, bool clamp)
{
    const float d = float(dmax) - float(dmin);
    float v = float(vmin);
    if (d != 0) {
        const float scale = (float(vmax) - float(vmin)) / d;
        v = float(vmin) + (float(x) - float(dmin)) * scale;
    }
    if (clamp)
        v = std::clamp(v, float(std::min(vmin, vmax)), float(std::max(vmin, vmax)));
    return v;
}

std::string floatText(float v) { return general(double(v), 9); }

bool command(const obc::Context &ctx, OBCNode n, std::string_view path, std::string_view verbAndArgs, std::string *reply)
{
    std::string text = handleOf(ctx, n);
    if (!path.empty())
        text += "*" + std::string(path);
    text += " " + std::string(verbAndArgs);
    return executeCommand(ctx, text, reply);
}

std::optional<std::string> query(const obc::Context &ctx, OBCNode n, std::string_view path)
{
    std::string reply;
    if (!n.h || !command(ctx, n, path, "GET", &reply) || isError(reply))
        return std::nullopt;
    return reply;
}

void writeAxes(const obc::Context &ctx, OBCNode n, AxisKind kind, std::string_view value, long format, bool incremental, const AxisRange ranges[3], bool clamp)
{
    static const int axes[7][3] = {{0, -1, -1}, {1, -1, -1}, {2, -1, -1}, {0, 1, -1}, {0, 2, -1}, {1, 2, -1}, {0, 1, 2}};
    if (!n.h || format < 0 || format > 6)
        return;
    const std::vector<double> nums = leadingNumbers(value);
    if (nums.empty())
        return;
    const char *property = kind == AxisKind::Position ? "TRANSFORMATION*POSITION" : kind == AxisKind::Scale ? "TRANSFORMATION*SCALING" : "TRANSFORMATION*CENTER";
    const uint32_t field = kind == AxisKind::Position ? OBC_TF_POSITION : kind == AxisKind::Scale ? OBC_TF_SCALING : OBC_TF_CENTER;
    // The current value: the interpreter's (the scene itself), else the host's.
    float cur[3] = {0, 0, 0};
    const std::optional<std::string> now = query(ctx, n, property);
    if (now) {
        const std::vector<double> v = leadingNumbers(*now);
        for (size_t k = 0; k < 3 && k < v.size(); ++k)
            cur[k] = float(v[k]);
    } else {
        const OBCTransform t = ctx.transform(n, field);
        const OBCVec3 v = kind == AxisKind::Position ? t.position : kind == AxisKind::Scale ? t.scaling : t.center;
        cur[0] = float(v.x), cur[1] = float(v.y), cur[2] = float(v.z);
    }
    bool inFormat[3] = {false, false, false};
    float mapped = 0;
    for (int k = 0; k < 3 && axes[format][k] >= 0; ++k) {
        const int a = axes[format][k];
        inFormat[a] = true;
        if (size_t(k) < nums.size()) // missing numbers repeat the last mapped one
            mapped = mapSingle(nums[size_t(k)], ranges[a].dmin, ranges[a].dmax, ranges[a].vmin, ranges[a].vmax, clamp);
        float &c = cur[a];
        if (kind == AxisKind::Center)
            c = incremental ? c - mapped : -mapped;
        else
            c = incremental ? c + mapped : mapped;
    }
    for (int a = 0; a < 3; ++a) {
        if (!inFormat[a] && incremental)
            cur[a] += cur[a]; // PB4J§3: the axes outside the format double [V, engine rule]
        if (kind == AxisKind::Scale && cur[a] < 0)
            cur[a] = 0;
    }
    const std::string text = floatText(cur[0]) + " " + floatText(cur[1]) + " " + floatText(cur[2]);
    std::string reply;
    if (command(ctx, n, property, "SET " + text, &reply))
        return;
    OBCTransform t = ctx.transform(n, field);
    OBCVec3 &v = kind == AxisKind::Position ? t.position : kind == AxisKind::Scale ? t.scaling : t.center;
    v = {cur[0], cur[1], cur[2]};
    ctx.setTransform(n, field, t);
}

namespace {

// The top-level `{ … }` groups of a reply.
std::vector<std::string_view> braceGroups(std::string_view s)
{
    std::vector<std::string_view> out;
    size_t depth = 0, start = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '{') {
            if (depth++ == 0)
                start = i + 1;
        } else if (s[i] == '}' && depth > 0 && --depth == 0) {
            out.push_back(s.substr(start, i - start));
        }
    }
    return out;
}

std::vector<std::string> words(std::string_view s, size_t max)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (out.size() < max) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
            ++i;
        if (i >= s.size() || s[i] == '{')
            break;
        const size_t a = i;
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])))
            ++i;
        out.emplace_back(s.substr(a, i - a));
    }
    return out;
}

} // namespace

std::string directorOf(const obc::Context &ctx, OBCNode n)
{
    std::string reply;
    if (!n.h || !executeCommand(ctx, "THIS_SCENE*STAGE*ANIMATION GET_DIRECTOR_DATA", &reply) || isError(reply))
        return {};
    const std::string self = handleOf(ctx, n);
    std::vector<std::pair<std::string, std::string>> directors; // path → location
    for (std::string_view g : braceGroups(reply)) {
        // `DIRECTOR <path> <n> <name> #<h> …`, `CONTAINER <path> <n> <name> #<h> …`
        // (a name with spaces: the handle is the first `#` word after it).
        const std::vector<std::string> w = words(g, 16);
        std::string handle;
        for (size_t k = 4; k < w.size() && handle.empty(); ++k)
            if (w[k].size() > 1 && w[k][0] == '#')
                handle = w[k];
        if (w.size() < 5 || handle.empty())
            continue;
        if (w[0] == "DIRECTOR") {
            directors.emplace_back(w[1], handle);
        } else if (w[0] == "CONTAINER" && handle == self) {
            const std::string dir = w[1].substr(0, std::min(w[1].rfind('/'), w[1].size()));
            for (const auto &[path, location] : directors)
                if (path == dir)
                    return location;
        }
    }
    return {};
}

} // namespace obc::datakit
