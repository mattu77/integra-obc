#include "Builtins.h"

#include "Format.h"
#include "Host.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

#include <chrono>
#include <cmath>
#include <ctime>
#include <random>
#include <regex>

namespace obc::vs {

namespace {

void localTime(const std::time_t *when, std::tm *out)
{
#ifdef _WIN32
    localtime_s(out, when);
#else
    localtime_r(when, out);
#endif
}

Value &self(Value *args)
{
    return args[0].kind() == VK::Ref ? *args[0].ref() : args[0];
}
const Value &arg(Value *args, int i)
{
    return args[i].kind() == VK::Ref ? *args[i].ref() : args[i];
}
QByteArray sarg(Value *args, int i)
{
    const Value &v = arg(args, i);
    return v.kind() == VK::String ? v.str() : fcstr(v);
}
double darg(Value *args, int i)
{
    return arg(args, i).toDouble();
}
qint32 iarg(Value *args, int i)
{
    return arg(args, i).toInt();
}
const float *varg(Value *args, int i)
{
    static const float zero[3] = {0, 0, 0};
    const Value &v = arg(args, i);
    return v.kind() == VK::Vertex ? v.v() : zero;
}
Value vtx(double x, double y, double z)
{
    return Value::fromVertex(float(x), float(y), float(z));
}
// An out parameter's storage (or a scratch value when the caller passed an rvalue).
Value &out(Value *args, int i)
{
    return args[i].kind() == VK::Ref ? *args[i].ref() : args[i];
}
Value stringArray(const QList<QByteArray> &items)
{
    auto *a = new ArrayBox;
    a->elem = Types::instance().string();
    for (const QByteArray &s : items)
        a->items.push_back(Value::fromString(s));
    return Value::fromBox(VK::Array, a);
}

double fixNan(double d)
{
    return std::isnan(d) ? indefinite() : d;
}

// --- maths ----------------------------------------------------------------------------------
double mSin(double x) { return fixNan(std::sin(x)); }
double mCos(double x) { return fixNan(std::cos(x)); }
double mTan(double x) { return fixNan(std::tan(x)); }
double mAsin(double x) { return fixNan(std::asin(x)); }
double mAcos(double x) { return fixNan(std::acos(x)); }
double mAtan(double x) { return fixNan(std::atan(x)); }
double mSinh(double x) { return fixNan(std::sinh(x)); }
double mCosh(double x) { return fixNan(std::cosh(x)); }
double mExp(double x) { return std::exp(x); }
double mLog(double x) { return x == 0 ? -std::numeric_limits<double>::infinity() : fixNan(std::log(x)); }
double mSqrt(double x) { return x < 0 ? 0.0 : std::sqrt(x); } // VO§3: negative → 0
double mSqr(double x) { return x * x; }
double mAbs(double x) { return std::fabs(x); }
double mFloor(double x) { return std::floor(x); }
double mCeil(double x) { return std::ceil(x); }
double mFix(double x) { return std::trunc(x); }
double mRound(double x) { return std::floor(x + 0.5); }

Value fAtan2(Frame &, const MemberInfo *, Value *a, int) { return Value::fromDouble(fixNan(std::atan2(darg(a, 0), darg(a, 1)))); }
Value fSign(Frame &, const MemberInfo *, Value *a, int)
{
    const double x = darg(a, 0);
    return Value::fromInt(x > 0 ? 1 : x < 0 ? -1 : 0);
}
Value fMinMax(Frame &, const MemberInfo *m, Value *a, int)
{
    const bool max = m->name == "Max";
    if (m->type->kind == TK::Integer) {
        const qint32 x = iarg(a, 0), y = iarg(a, 1);
        return Value::fromInt(max ? qMax(x, y) : qMin(x, y));
    }
    const double x = darg(a, 0), y = darg(a, 1);
    return Value::fromDouble(max ? (x > y ? x : y) : (x < y ? x : y));
}

std::mt19937 &rng()
{
    static std::mt19937 r(std::random_device{}());
    return r;
}
Value fRandom(Frame &, const MemberInfo *, Value *a, int n)
{
    if (n == 0)
        return Value::fromDouble(std::uniform_real_distribution<double>(0.0, 1.0)(rng()));
    const qint32 i = iarg(a, 0);
    if (i <= 0)
        return Value::fromInt(0); // D3
    return Value::fromInt(std::uniform_int_distribution<qint32>(0, i - 1)(rng()));
}
Value fTick(Frame &, const MemberInfo *, Value *, int)
{
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return Value::fromInt(qint32(quint32(quint64(ms))));
}

// --- vectors ---------------------------------------------------------------------------------
double dot(const float *a, const float *b) { return double(a[0]) * b[0] + double(a[1]) * b[1] + double(a[2]) * b[2]; }
double len(const float *a) { return std::sqrt(dot(a, a)); }
std::array<double, 3> sub3(const float *a, const float *b) { return {double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]}; }
std::array<double, 3> cross3(const std::array<double, 3> &a, const std::array<double, 3> &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double len3(const std::array<double, 3> &a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
std::array<double, 3> d3(const float *a) { return {a[0], a[1], a[2]}; }

Value fVertex(Frame &, const MemberInfo *, Value *a, int n)
{
    if (n == 3)
        return vtx(darg(a, 0), darg(a, 1), darg(a, 2));
    const double d = darg(a, 0);
    return vtx(d, d, d);
}
Value fColor(Frame &, const MemberInfo *, Value *a, int n)
{
    return Value::fromColor(darg(a, 0), darg(a, 1), darg(a, 2), n > 3 ? darg(a, 3) : 1.0);
}
Value fDistance(Frame &, const MemberInfo *m, Value *a, int)
{
    const auto d = sub3(varg(a, 0), varg(a, 1));
    const double s = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    return Value::fromDouble(m->name == "Distance2" ? s : std::sqrt(s));
}
Value fAngle(Frame &, const MemberInfo *, Value *a, int)
{
    const float *x = varg(a, 0), *y = varg(a, 1);
    const double l = len(x) * len(y);
    return Value::fromDouble(l == 0 ? 0.0 : fixNan(std::acos(qBound(-1.0, dot(x, y) / l, 1.0))));
}
Value fDeterminant(Frame &, const MemberInfo *, Value *a, int)
{
    const auto c = cross3(d3(varg(a, 1)), d3(varg(a, 2)));
    const float *x = varg(a, 0);
    return Value::fromDouble(x[0] * c[0] + x[1] * c[1] + x[2] * c[2]);
}
Value fTriangleArea(Frame &, const MemberInfo *, Value *a, int)
{
    return Value::fromDouble(len3(cross3(sub3(varg(a, 1), varg(a, 0)), sub3(varg(a, 2), varg(a, 0)))) / 2);
}
Value fTriangleCenter(Frame &, const MemberInfo *, Value *a, int)
{
    const float *x = varg(a, 0), *y = varg(a, 1), *z = varg(a, 2);
    return vtx((double(x[0]) + y[0] + z[0]) / 3, (double(x[1]) + y[1] + z[1]) / 3, (double(x[2]) + y[2] + z[2]) / 3);
}
Value fPlaneLine(Frame &, const MemberInfo *, Value *a, int)
{
    const auto p = d3(varg(a, 0)), nrm = d3(varg(a, 1)), l = d3(varg(a, 2)), dir = d3(varg(a, 3));
    const double den = nrm[0] * dir[0] + nrm[1] * dir[1] + nrm[2] * dir[2];
    if (den == 0)
        return vtx(0, 0, 0);
    const double t = (nrm[0] * (p[0] - l[0]) + nrm[1] * (p[1] - l[1]) + nrm[2] * (p[2] - l[2])) / den;
    return vtx(l[0] + t * dir[0], l[1] + t * dir[1], l[2] + t * dir[2]);
}
Value fLineLine(Frame &, const MemberInfo *, Value *a, int)
{
    // The point on line 1 closest to line 2.
    const auto p1 = d3(varg(a, 0)), d1 = d3(varg(a, 1)), p2 = d3(varg(a, 2)), d2 = d3(varg(a, 3));
    const auto n = cross3(d1, d2);
    const double nn = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    if (nn == 0)
        return vtx(p1[0], p1[1], p1[2]);
    const std::array<double, 3> w{p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2]};
    const auto c = cross3(w, d2);
    const double t = (c[0] * n[0] + c[1] * n[1] + c[2] * n[2]) / nn;
    return vtx(p1[0] + t * d1[0], p1[1] + t * d1[1], p1[2] + t * d1[2]);
}

// --- strings ---------------------------------------------------------------------------------
Value fLen(Frame &, const MemberInfo *, Value *a, int) { return Value::fromInt(qint32(sarg(a, 0).size())); }
Value fAsc(Frame &, const MemberInfo *, Value *a, int) { return Value::fromInt(utf8Asc(sarg(a, 0))); }
Value fChr(Frame &, const MemberInfo *, Value *a, int) { return Value::fromString(utf8Chr(iarg(a, 0))); }
Value fIntToString(Frame &, const MemberInfo *, Value *a, int n)
{
    const qint32 v = iarg(a, 0), w = qBound(0, iarg(a, 1), 400);
    const bool zeros = n > 2 && arg(a, 2).b() && v >= 0; // VO§3: no zero padding for negatives
    char buf[512];
    std::snprintf(buf, sizeof buf, zeros ? "%0*d" : "%*d", w, v);
    return Value::fromString(buf);
}
Value fDoubleToString(Frame &, const MemberInfo *, Value *a, int n)
{
    return Value::fromString(cformat("%*.*f", n > 2 ? iarg(a, 2) : 0, iarg(a, 1), darg(a, 0)));
}

QByteArray substr(const QByteArray &s, qint32 pos, qint32 len)
{
    if (pos < 0 || pos >= s.size() || len <= 0)
        return {};
    return s.mid(pos, len);
}

Value sLength(Frame &, const Value &s) { return Value::fromInt(qint32(s.kind() == VK::String ? s.str().size() : 0)); }
Value sFind(Frame &, const MemberInfo *, Value *a, int) { return Value::fromInt(qint32(self(a).str().indexOf(sarg(a, 1)))); }
Value sRFind(Frame &, const MemberInfo *, Value *a, int)
{
    const QByteArray &s = self(a).str(), t = sarg(a, 1);
    return Value::fromInt(qint32(t.isEmpty() ? s.size() : s.lastIndexOf(t)));
}
Value sFindOf(Frame &, const MemberInfo *m, Value *a, int)
{
    const std::string s = self(a).str().toStdString(), c = sarg(a, 1).toStdString();
    size_t r = std::string::npos;
    if (m->name == "FindFirstOf")
        r = s.find_first_of(c);
    else if (m->name == "FindLastOf")
        r = s.find_last_of(c);
    else if (m->name == "FindFirstNotOf")
        r = s.find_first_not_of(c);
    else
        r = s.find_last_not_of(c);
    return Value::fromInt(r == std::string::npos ? -1 : qint32(r));
}
Value sGetSubstring(Frame &, const MemberInfo *, Value *a, int) { return Value::fromString(substr(self(a).str(), iarg(a, 1), iarg(a, 2))); }
Value sLeft(Frame &, const MemberInfo *, Value *a, int)
{
    const qint32 n = iarg(a, 1);
    return Value::fromString(n <= 0 ? QByteArray() : self(a).str().left(n));
}
Value sRight(Frame &, const MemberInfo *, Value *a, int)
{
    const qint32 n = iarg(a, 1);
    return Value::fromString(n <= 0 ? QByteArray() : self(a).str().right(n));
}
Value sGetChar(Frame &, const MemberInfo *, Value *a, int) { return Value::fromString(substr(self(a).str(), iarg(a, 1), 1)); }
Value sStartsWith(Frame &, const MemberInfo *, Value *a, int) { return Value::fromBool(self(a).str().startsWith(sarg(a, 1))); }
Value sEndsWith(Frame &, const MemberInfo *, Value *a, int) { return Value::fromBool(self(a).str().endsWith(sarg(a, 1))); }
Value sMakeUpper(Frame &, const MemberInfo *, Value *a, int)
{
    for (char &c : self(a).strMut())
        if (c >= 'a' && c <= 'z')
            c = char(c - 32); // ASCII only (VO§2.11)
    return {};
}
Value sMakeLower(Frame &, const MemberInfo *, Value *a, int)
{
    for (char &c : self(a).strMut())
        if (c >= 'A' && c <= 'Z')
            c = char(c + 32);
    return {};
}
bool asciiSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
Value sTrim(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    qsizetype b = 0, e = s.size();
    while (b < e && asciiSpace(s[b]))
        ++b;
    while (e > b && asciiSpace(s[e - 1]))
        --e;
    s = s.mid(b, e - b);
    return {};
}
Value sAppend(Frame &, const MemberInfo *, Value *a, int)
{
    self(a).strMut() += sarg(a, 1);
    return {};
}
Value sPrepend(Frame &, const MemberInfo *, Value *a, int)
{
    self(a).strMut().prepend(sarg(a, 1));
    return {};
}
Value sInsert(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const qint32 p = iarg(a, 1);
    if (p >= 0 && p <= s.size())
        s.insert(p, sarg(a, 2));
    return {};
}
Value sErase(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const qint32 p = iarg(a, 1), n = iarg(a, 2);
    if (p >= 0 && p < s.size() && n > 0)
        s.remove(p, n);
    return {};
}
Value sEraseChar(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const qint32 p = iarg(a, 1);
    if (p >= 0 && p < s.size())
        s.remove(p, 1);
    return {};
}
Value sReplace(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const qint32 p = iarg(a, 1), n = iarg(a, 2);
    if (p >= 0 && p <= s.size())
        s.replace(p, qMax(0, n), sarg(a, 3));
    return {};
}
Value sReplaceChar(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const qint32 p = iarg(a, 1);
    if (p >= 0 && p < s.size())
        s.replace(p, 1, sarg(a, 2).left(1));
    return {};
}
Value sPad(Frame &, const MemberInfo *m, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const qint32 w = iarg(a, 1);
    const QByteArray c = sarg(a, 2).left(1);
    if (c.isEmpty() || w <= s.size())
        return {};
    const QByteArray pad(w - s.size(), c[0]);
    if (m->name == "PadLeft")
        s.prepend(pad);
    else
        s.append(pad);
    return {};
}
Value sSplit(Frame &, const MemberInfo *, Value *a, int)
{
    const QByteArray s = self(a).str(), seps = sarg(a, 1);
    QList<QByteArray> parts;
    if (seps.isEmpty()) {
        // VO§2.11: runs of whitespace, no empty fields.
        QByteArray cur;
        for (char c : s) {
            if (asciiSpace(c)) {
                if (!cur.isEmpty())
                    parts << cur;
                cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.isEmpty())
            parts << cur;
    } else {
        QByteArray cur;
        for (char c : s) {
            if (seps.contains(c)) {
                parts << cur;
                cur.clear();
            } else {
                cur += c;
            }
        }
        parts << cur;
        if (s.isEmpty())
            parts.clear();
    }
    out(a, 2) = stringArray(parts);
    return {};
}
Value sTclSplit(Frame &, const MemberInfo *, Value *a, int)
{
    const QByteArray s = self(a).str();
    QList<QByteArray> parts;
    qsizetype i = 0;
    while (i < s.size()) {
        while (i < s.size() && asciiSpace(s[i]))
            ++i;
        if (i >= s.size())
            break;
        QByteArray cur;
        if (s[i] == '{') {
            int depth = 1;
            ++i;
            while (i < s.size() && depth > 0) {
                if (s[i] == '{')
                    ++depth;
                else if (s[i] == '}' && --depth == 0)
                    break;
                cur += s[i++];
            }
            ++i;
        } else if (s[i] == '"') {
            ++i;
            while (i < s.size() && s[i] != '"') {
                if (s[i] == '\\' && i + 1 < s.size())
                    ++i;
                cur += s[i++];
            }
            ++i;
        } else {
            while (i < s.size() && !asciiSpace(s[i]))
                cur += s[i++];
        }
        parts << cur;
    }
    out(a, 1) = stringArray(parts);
    return {};
}
Value sJoin(Frame &, const MemberInfo *, Value *a, int)
{
    const Value &arr = arg(a, 1);
    QByteArray r;
    if (arr.kind() == VK::Array) {
        const QByteArray sep = sarg(a, 2);
        bool first = true;
        for (const Value &v : arr.array().items) {
            if (!first)
                r += sep;
            first = false;
            r += v.kind() == VK::String ? v.str() : fcstr(v);
        }
    }
    self(a).strMut() = r;
    return {};
}
Value sSubstitute(Frame &, const MemberInfo *, Value *a, int)
{
    // VO§2.11: ECMAScript regular expressions, $n back-references.
    QByteArray &s = self(a).strMut();
    const std::string pattern = sarg(a, 1).toStdString(), repl = sarg(a, 2).toStdString();
    const bool global = arg(a, 3).b();
    try {
        const std::regex re(pattern, std::regex::ECMAScript);
        const std::string in = s.toStdString();
        std::string result;
        int count = 0;
        auto it = std::sregex_iterator(in.begin(), in.end(), re);
        auto last = in.cbegin();
        for (; it != std::sregex_iterator(); ++it) {
            const std::smatch &m = *it;
            result.append(last, m[0].first);
            result += m.format(repl);
            last = m[0].second;
            ++count;
            if (!global)
                break;
        }
        result.append(last, in.cend());
        s = QByteArray::fromStdString(result);
        return Value::fromInt(count);
    } catch (const std::regex_error &) {
        return Value::fromInt(0);
    }
}
Value sMatch(Frame &, const MemberInfo *, Value *a, int)
{
    try {
        const std::regex re(sarg(a, 1).toStdString(), std::regex::ECMAScript);
        const std::string s = self(a).str().toStdString();
        return Value::fromBool(std::regex_search(s, re));
    } catch (const std::regex_error &) {
        return Value::fromBool(false);
    }
}
Value sUrlEncode(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    s = s.toPercentEncoding();
    return {};
}
Value sUrlDecode(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    s = QByteArray::fromPercentEncoding(s);
    return {};
}
// Windows-1250 (the user machines' code page, VO§2.11) for the non-ASCII part.
const char16_t kCp1250[128] = {
    0x20AC, 0xFFFD, 0x201A, 0xFFFD, 0x201E, 0x2026, 0x2020, 0x2021, 0xFFFD, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179,
    0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0xFFFD, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A,
    0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
    0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C,
    0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
    0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
    0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7, 0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
    0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7, 0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};
Value sAnsiToUtf8(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    QByteArray r;
    for (char c : std::as_const(s))
        r += uchar(c) < 0x80 ? QByteArray(1, c) : utf8Chr(kCp1250[uchar(c) - 0x80]);
    s = r;
    return {};
}
Value sUtf8ToAnsi(Frame &, const MemberInfo *, Value *a, int)
{
    QByteArray &s = self(a).strMut();
    const QString u = QString::fromUtf8(s);
    QByteArray r;
    for (QChar ch : u) {
        if (ch.unicode() < 0x80) {
            r += char(ch.unicode());
            continue;
        }
        char b = '?';
        for (int i = 0; i < 128; ++i)
            if (kCp1250[i] == ch.unicode()) {
                b = char(0x80 + i);
                break;
            }
        r += b;
    }
    s = r;
    return {};
}

// --- vertices ---------------------------------------------------------------------------------
Value vLength(Frame &, const Value &v) { return Value::fromDouble(v.kind() == VK::Vertex ? len(v.v()) : 0.0); }
Value vNorm(Frame &, const MemberInfo *, Value *a, int) { return Value::fromDouble(len(self(a).v())); }
Value vSquaredNorm(Frame &, const MemberInfo *, Value *a, int) { return Value::fromDouble(dot(self(a).v(), self(a).v())); }
Value vNormalize(Frame &, const MemberInfo *, Value *a, int)
{
    Value &v = self(a);
    const double l = len(v.v());
    if (l > 0) {
        float *p = v.vMut();
        for (int i = 0; i < 3; ++i)
            p[i] = float(p[i] / l);
    }
    return Value::fromDouble(l);
}
Value vProjectOnVector(Frame &, const MemberInfo *, Value *a, int)
{
    const float *v = self(a).v(), *w = varg(a, 1);
    const double ww = dot(w, w);
    const double t = ww == 0 ? 0 : dot(v, w) / ww;
    return vtx(w[0] * t, w[1] * t, w[2] * t);
}
Value vProjectOnLine(Frame &, const MemberInfo *, Value *a, int)
{
    const float *v = self(a).v(), *p = varg(a, 1), *q = varg(a, 2);
    const auto d = sub3(q, p), vp = sub3(v, p);
    const double dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    const double t = dd == 0 ? 0 : (vp[0] * d[0] + vp[1] * d[1] + vp[2] * d[2]) / dd;
    return vtx(p[0] + t * d[0], p[1] + t * d[1], p[2] + t * d[2]);
}
Value vDistanceToLine(Frame &f, const MemberInfo *m, Value *a, int n)
{
    const Value proj = vProjectOnLine(f, m, a, n);
    return Value::fromDouble(len3(sub3(self(a).v(), proj.v())));
}
Value vDistanceToPlane(Frame &, const MemberInfo *m, Value *a, int)
{
    const float *v = self(a).v(), *nrm = varg(a, 1), *p = varg(a, 2);
    const double l = len(nrm);
    const auto d = sub3(v, p);
    const double s = l == 0 ? 0 : (d[0] * nrm[0] + d[1] * nrm[1] + d[2] * nrm[2]) / l;
    return Value::fromDouble(m->name == "DistanceToPlaneSigned" ? s : std::fabs(s));
}
Value vMirrorAroundVector(Frame &f, const MemberInfo *m, Value *a, int n)
{
    const Value p = vProjectOnVector(f, m, a, n);
    const float *v = self(a).v();
    return vtx(2.0 * p.v()[0] - v[0], 2.0 * p.v()[1] - v[1], 2.0 * p.v()[2] - v[2]);
}
Value vMirrorAroundLine(Frame &f, const MemberInfo *m, Value *a, int n)
{
    const Value p = vProjectOnLine(f, m, a, n);
    const float *v = self(a).v();
    return vtx(2.0 * p.v()[0] - v[0], 2.0 * p.v()[1] - v[1], 2.0 * p.v()[2] - v[2]);
}
Value vFaceOutputNormal(Frame &, const MemberInfo *, Value *a, int)
{
    const auto nrm = cross3(sub3(varg(a, 2), varg(a, 1)), sub3(varg(a, 3), varg(a, 1)));
    const float *v = self(a).v();
    return Value::fromDouble(nrm[0] * v[0] + nrm[1] * v[1] + nrm[2] * v[2]);
}

// --- colours -----------------------------------------------------------------------------------
template<int I>
Value cGet(Frame &, const Value &c) { return Value::fromDouble(c.kind() == VK::Color ? c.color()[I] : 0.0); }
template<int I>
void cSet(Frame &, Value &c, const Value &v) { c.colorMut()[I] = v.toDouble(); }
template<int I>
Value cGet8(Frame &, const Value &c) { return Value::fromInt(c.kind() == VK::Color ? qint32(std::lround(c.color()[I] * 255.0)) : 0); }
template<int I>
void cSet8(Frame &, Value &c, const Value &v) { c.colorMut()[I] = v.toInt() / 255.0; }
Value cRgb(Frame &, const Value &c)
{
    return c.kind() == VK::Color ? vtx(c.color()[0], c.color()[1], c.color()[2]) : vtx(0, 0, 0);
}
void cSetRgb(Frame &, Value &c, const Value &v)
{
    auto &k = c.colorMut();
    for (int i = 0; i < 3; ++i)
        k[size_t(i)] = v.kind() == VK::Vertex ? v.v()[i] : 0;
}
Value cGetRGB(Frame &, const MemberInfo *m, Value *a, int n)
{
    const auto &c = self(a).color();
    const bool eight = m->name.endsWith('8');
    for (int i = 1; i < n; ++i)
        out(a, i) = eight ? Value::fromInt(qint32(std::lround(c[size_t(i - 1)] * 255.0))) : Value::fromDouble(c[size_t(i - 1)]);
    return {};
}
Value cSetRGB(Frame &, const MemberInfo *m, Value *a, int n)
{
    auto &c = self(a).colorMut();
    const bool eight = m->name.endsWith('8');
    for (int i = 1; i < n; ++i)
        c[size_t(i - 1)] = eight ? iarg(a, i) / 255.0 : darg(a, i);
    return {};
}

// --- matrices ----------------------------------------------------------------------------------
using M4 = std::array<double, 16>;
M4 mul(const M4 &x, const M4 &y)
{
    M4 o{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += x[size_t(k * 4 + r)] * y[size_t(c * 4 + k)];
            o[size_t(c * 4 + r)] = s;
        }
    return o;
}
M4 identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }
M4 rotation(double deg, double x, double y, double z)
{
    const double l = std::sqrt(x * x + y * y + z * z);
    if (l == 0)
        return identity();
    x /= l;
    y /= l;
    z /= l;
    const double r = deg * M_PI / 180.0, c = std::cos(r), s = std::sin(r), t = 1 - c;
    return {t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0, t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
            t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0, 0, 0, 0, 1};
}
double det3(const M4 &m, int a, int b, int c, int r0, int r1, int r2)
{
    auto e = [&](int col, int row) { return m[size_t(col * 4 + row)]; };
    return e(a, r0) * (e(b, r1) * e(c, r2) - e(c, r1) * e(b, r2)) - e(b, r0) * (e(a, r1) * e(c, r2) - e(c, r1) * e(a, r2))
           + e(c, r0) * (e(a, r1) * e(b, r2) - e(b, r1) * e(a, r2));
}
double det4(const M4 &m)
{
    return m[0] * det3(m, 1, 2, 3, 1, 2, 3) - m[4] * det3(m, 0, 2, 3, 1, 2, 3) + m[8] * det3(m, 0, 1, 3, 1, 2, 3)
           - m[12] * det3(m, 0, 1, 2, 1, 2, 3);
}
bool invert(const M4 &m, M4 &inv)
{
    const double d = det4(m);
    if (d == 0)
        return false;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            int cols[3], rows[3], k = 0, j = 0;
            for (int i = 0; i < 4; ++i) {
                if (i != c)
                    cols[k++] = i;
                if (i != r)
                    rows[j++] = i;
            }
            const double cof = det3(m, cols[0], cols[1], cols[2], rows[0], rows[1], rows[2]) * (((r + c) % 2) ? -1 : 1);
            inv[size_t(r * 4 + c)] = cof / d; // transposed cofactor
        }
    return true;
}
Value mMethod(Frame &, const MemberInfo *m, Value *a, int n)
{
    Value &s = self(a);
    const QByteArray &name = m->name;
    if (name == "GetTranslation") {
        const auto &x = s.matrix();
        return vtx(x[12], x[13], x[14]);
    }
    if (name == "GetDeterminant")
        return Value::fromDouble(det4(s.matrix()));
    if (name == "GetScaling" || name == "GetScaling2") {
        const auto &x = s.matrix();
        return vtx(std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]), std::sqrt(x[4] * x[4] + x[5] * x[5] + x[6] * x[6]),
                   std::sqrt(x[8] * x[8] + x[9] * x[9] + x[10] * x[10]));
    }
    if (name == "GetRotation") {
        const auto &x = s.matrix();
        const double sx = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        const double sz = std::sqrt(x[8] * x[8] + x[9] * x[9] + x[10] * x[10]);
        const double ry = std::asin(qBound(-1.0, -x[2] / (sx ? sx : 1), 1.0));
        const double rx = std::atan2(x[6], x[10] / (sz ? sz : 1) * (sz ? sz : 1));
        const double rz = std::atan2(x[1], x[0]);
        return vtx(rx * 180 / M_PI, ry * 180 / M_PI, rz * 180 / M_PI);
    }
    if (name == "Invert") {
        M4 inv{};
        if (!invert(s.matrix(), inv))
            return Value::fromBool(false);
        s.matrixMut() = inv;
        return Value::fromBool(true);
    }
    M4 &x = s.matrixMut();
    if (name == "LoadIdentity") {
        x = identity();
    } else if (name == "Transpose") {
        M4 t{};
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                t[size_t(c * 4 + r)] = x[size_t(r * 4 + c)];
        x = t;
    } else if (name == "Translate") {
        const float *v = varg(a, 1);
        M4 t = identity();
        t[12] = v[0];
        t[13] = v[1];
        t[14] = v[2];
        x = mul(x, t);
    } else if (name == "Scale") {
        const float *v = varg(a, 1);
        M4 t = identity();
        t[0] = v[0];
        t[5] = v[1];
        t[10] = v[2];
        x = mul(x, t);
    } else if (name == "RotateX") {
        x = mul(x, rotation(darg(a, 1), 1, 0, 0));
    } else if (name == "RotateY") {
        x = mul(x, rotation(darg(a, 1), 0, 1, 0));
    } else if (name == "RotateZ") {
        x = mul(x, rotation(darg(a, 1), 0, 0, 1));
    } else if (name == "Rotate") {
        if (n == 3) {
            const float *v = varg(a, 2);
            x = mul(x, rotation(darg(a, 1), v[0], v[1], v[2]));
        } else {
            const float *v = varg(a, 1);
            x = mul(mul(mul(x, rotation(v[2], 0, 0, 1)), rotation(v[1], 0, 1, 0)), rotation(v[0], 1, 0, 0));
        }
    } else if (name == "Ortho" || name == "Frustum") {
        const double l = darg(a, 1), r = darg(a, 2), b = darg(a, 3), t = darg(a, 4), nn = darg(a, 5), ff = darg(a, 6);
        M4 p{};
        if (name == "Ortho") {
            p = identity();
            p[0] = 2 / (r - l);
            p[5] = 2 / (t - b);
            p[10] = -2 / (ff - nn);
            p[12] = -(r + l) / (r - l);
            p[13] = -(t + b) / (t - b);
            p[14] = -(ff + nn) / (ff - nn);
        } else {
            p[0] = 2 * nn / (r - l);
            p[5] = 2 * nn / (t - b);
            p[8] = (r + l) / (r - l);
            p[9] = (t + b) / (t - b);
            p[10] = -(ff + nn) / (ff - nn);
            p[11] = -1;
            p[14] = -2 * ff * nn / (ff - nn);
        }
        x = mul(x, p);
    } else if (name == "Perspective") {
        const double fov = darg(a, 1), asp = darg(a, 2), nn = darg(a, 3), ff = darg(a, 4);
        const double f = 1 / std::tan(fov * M_PI / 360.0);
        M4 p{};
        p[0] = f / (asp ? asp : 1);
        p[5] = f;
        p[10] = (ff + nn) / (nn - ff);
        p[11] = -1;
        p[14] = 2 * ff * nn / (nn - ff);
        x = mul(x, p);
    }
    return {};
}

// --- date and time (VO§2.9) ---------------------------------------------------------------------
std::tm tmOf(const DateTimeBox &d)
{
    std::tm t{};
    t.tm_year = d.year - 1900;
    t.tm_mon = d.month - 1;
    t.tm_mday = d.day;
    t.tm_hour = d.hour;
    t.tm_min = d.minute;
    t.tm_sec = d.second;
    t.tm_isdst = -1;
    return t;
}
void fromTm(DateTimeBox &d, const std::tm &t)
{
    d.year = t.tm_year + 1900;
    d.month = t.tm_mon + 1;
    d.day = t.tm_mday;
    d.hour = t.tm_hour;
    d.minute = t.tm_min;
    d.second = t.tm_sec;
    d.dayOfWeek = t.tm_wday;
    d.dayOfYear = t.tm_yday;
}
template<int DateTimeBox::*F>
Value dGet(Frame &, const Value &d) { return Value::fromInt(d.kind() == VK::DateTime ? d.dateTime().*F : 0); }
template<int DateTimeBox::*F>
void dSet(Frame &, Value &d, const Value &v) { d.dateTimeMut().*F = v.toInt(); }
Value dTotal(Frame &, const Value &d)
{
    if (d.kind() != VK::DateTime)
        return Value::fromInt(0);
    std::tm t = tmOf(d.dateTime());
    return Value::fromInt(qint32(std::mktime(&t)));
}
void dSetTotal(Frame &, Value &d, const Value &v)
{
    const std::time_t s = v.toInt();
    std::tm t{};
    localTime(&s, &t);
    fromTm(d.dateTimeMut(), t);
}
Value dNormalize(Frame &, const MemberInfo *, Value *a, int)
{
    DateTimeBox &d = self(a).dateTimeMut();
    std::tm t = tmOf(d);
    std::mktime(&t);
    fromTm(d, t);
    return {};
}
Value dToString(Frame &, const MemberInfo *, Value *a, int)
{
    // C asctime without the newline; the weekday as stored (stale until Normalize).
    static const char *days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const DateTimeBox &d = self(a).dateTime();
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.3s %.3s%3d %.2d:%.2d:%.2d %d", days[((d.dayOfWeek % 7) + 7) % 7],
                  months[((d.month - 1) % 12 + 12) % 12], d.day, d.hour, d.minute, d.second, d.year);
    return Value::fromString(buf);
}
Value fCurrentTime(Frame &, const MemberInfo *, Value *, int)
{
    const std::time_t now = std::time(nullptr);
    std::tm t{};
    localTime(&now, &t);
    auto *d = new DateTimeBox;
    fromTm(*d, t);
    return Value::fromBox(VK::DateTime, d);
}

// --- uuids ----------------------------------------------------------------------------------------
QByteArray uuidText(const Value &u)
{
    if (u.kind() != VK::Uuid)
        return {};
    const QByteArray h = QByteArray(reinterpret_cast<const char *>(u.uuid().b.data()), 16).toHex().toUpper();
    return h.left(8) + '-' + h.mid(8, 4) + '-' + h.mid(12, 4) + '-' + h.mid(16);
}
Value uString(Frame &, const Value &u) { return Value::fromString(uuidText(u)); }
Value uFull(Frame &, const Value &u) { return Value::fromString('<' + uuidText(u) + '>'); }
Value uGenerate(Frame &, const MemberInfo *, Value *a, int)
{
    const QByteArray r = QUuid::createUuid().toRfc4122();
    std::memcpy(self(a).uuidMut().b.data(), r.constData(), 16);
    return {};
}

// --- arrays ---------------------------------------------------------------------------------------
Value aSize(Frame &, const Value &a) { return Value::fromInt(a.kind() == VK::Array ? qint32(a.array().items.size()) : 0); }
Value aUBound(Frame &, const Value &a) { return Value::fromInt(a.kind() == VK::Array ? qint32(a.array().items.size()) - 1 : -1); }
Value aLBound(Frame &, const Value &) { return Value::fromInt(0); }
void aSetSize(Frame &, Value &a, const Value &v)
{
    if (a.kind() != VK::Array)
        return;
    ArrayBox &b = a.arrayMut();
    const qint32 n = qMax(0, v.toInt()); // D3: a negative size clamps to 0
    while (b.items.size() > size_t(n))
        b.items.pop_back();
    while (b.items.size() < size_t(n))
        b.items.push_back(defaultValue(b.elem));
    return;
}
Value aPush(Frame &, const MemberInfo *, Value *a, int)
{
    Value &s = self(a);
    if (s.kind() == VK::Array)
        s.arrayMut().items.push_back(arg(a, 1));
    return {};
}
Value aPop(Frame &, const MemberInfo *, Value *a, int)
{
    Value &s = self(a);
    if (s.kind() == VK::Array && !s.array().items.empty())
        s.arrayMut().items.pop_back();
    return {};
}
Value aClear(Frame &, const MemberInfo *, Value *a, int)
{
    Value &s = self(a);
    if (s.kind() == VK::Array)
        s.arrayMut().items.clear();
    return {};
}
Value aInsert(Frame &, const MemberInfo *, Value *a, int)
{
    Value &s = self(a);
    if (s.kind() != VK::Array)
        return {};
    auto &items = s.arrayMut().items;
    const qint32 i = iarg(a, 1);
    if (i >= 0 && size_t(i) <= items.size())
        items.insert(items.begin() + i, arg(a, 2));
    return {};
}
Value aErase(Frame &, const MemberInfo *, Value *a, int)
{
    Value &s = self(a);
    if (s.kind() != VK::Array)
        return {};
    auto &items = s.arrayMut().items;
    const qint32 i = iarg(a, 1);
    if (i >= 0 && size_t(i) < items.size())
        items.erase(items.begin() + i);
    return {};
}
Value aSort(Frame &f, const MemberInfo *, Value *a, int)
{
    // Sort(obj, "name"): a comparison function (a, b) As Integer of obj's
    // script, or of this script when obj is Null (VL§8.1).
    Value &s = self(a);
    if (s.kind() != VK::Array)
        return {};
    const ObjRef target = arg(a, 1).obj();
    const QByteArray name = sarg(a, 2).toLower();
    Instance *inst = target.isNull() ? f.inst : f.inst->host->instanceOf(target.handle);
    if (!inst)
        return {};
    const int pi = inst->program->procIndex.value(name, -1);
    if (pi < 0)
        return {};
    const Proc *proc = inst->program->procs[size_t(pi)];
    if (proc->params.size() != 2)
        return {};
    auto &items = s.arrayMut().items;
    std::stable_sort(items.begin(), items.end(), [&](const Value &x, const Value &y) {
        return f.inst->host->call(*inst, proc, {x, y}).toInt() < 0;
    });
    return {};
}

// --- string maps ---------------------------------------------------------------------------------
Value smSize(Frame &, const Value &m) { return Value::fromInt(m.kind() == VK::StringMap ? qint32(m.stringMap().map.size()) : 0); }
Value smMethod(Frame &, const MemberInfo *m, Value *a, int)
{
    Value &s = self(a);
    if (s.kind() != VK::StringMap)
        return {};
    if (m->name == "Clear")
        s.stringMapMut().map.clear();
    else if (m->name == "ContainsKey")
        return Value::fromBool(s.stringMap().map.contains(sarg(a, 1)));
    else if (m->name == "DeleteKey")
        s.stringMapMut().map.remove(sarg(a, 1));
    else if (m->name == "GetKeys")
        out(a, 1) = stringArray(s.stringMap().map.keys());
    return {};
}

// --- shared memory (VR§4.5) ------------------------------------------------------------------------
Value shmMethod(Frame &f, const MemberInfo *m, Value *a, int)
{
    const ObjRef o = arg(a, 0).obj();
    if (o.isNull())
        return defaultValue(m->type);
    Host *h = f.inst->host;
    const QByteArray &n = m->name;
    if (n == "ContainsKey")
        return Value::fromBool(h->map(o.handle).values.contains(sarg(a, 1)));
    if (n == "CreateKey") {
        SharedMap &sm = h->map(o.handle);
        if (!sm.values.contains(sarg(a, 1)))
            sm.values.insert(sarg(a, 1), Value()); // no change callback [I]
        return Value::fromBool(true);
    }
    if (n == "DeleteKey")
        return Value::fromBool(h->mapDelete(o.handle, sarg(a, 1)));
    if (n == "GetKeys") {
        out(a, 1) = stringArray(h->map(o.handle).values.keys());
        return {};
    }
    if (n == "RegisterChangedCallback" || n == "UnregisterChangedCallback") {
        if (f.inst->holder && f.inst->holder->instance.get() == f.inst)
            h->mapSubscribe(o.handle, f.inst->holder->instance, sarg(a, 1), n.startsWith("Register"));
        return {};
    }
    if (n == "SetValueDelayed") {
        h->mapSet(o.handle, sarg(a, 1), arg(a, 2), false);
        return Value::fromBool(true);
    }
    return defaultValue(m->type); // SaveToDb / LoadFromDb: policy VR§10, S3
}

// --- base members implemented here ------------------------------------------------------------------
Value bVizId(Frame &f, const Value &o) { return Value::fromInt(qint32(f.inst->host->model()->vizId(o.obj()))); }
Value bValid(Frame &f, const Value &o) { return Value::fromBool(!o.obj().isNull() && f.inst->host->model()->valid(o.obj())); }

// --- parameters (VR§5) and the other host procedures ----------------------------------------------
Value pGet(Frame &f, const MemberInfo *m, Value *a, int)
{
    return f.inst->host->getParameterValue(*f.inst, sarg(a, 0), m->type);
}

QList<QByteArray> stringItems(const Value &v)
{
    QList<QByteArray> out;
    if (v.kind() == VK::Array)
        for (const Value &e : v.array().items)
            out << (e.kind() == VK::String ? e.str() : fcstr(e));
    return out;
}

// The registration calls (sg.md VSG§1.1): only inside OnInitParameters.
Value pRegister(Frame &f, const MemberInfo *m, Value *a, int n)
{
    Instance &inst = *f.inst;
    if (!inst.registering)
        return {};
    const QByteArray &k = m->name;
    if (k.startsWith("RegisterPlugin")) {
        if (k == "RegisterPlugin")
            inst.pluginName = sarg(a, 0);
        else if (k == "RegisterPluginFolder")
            inst.pluginFolder = sarg(a, 0);
        else if (k == "RegisterPluginType")
            inst.pluginType = iarg(a, 0);
        else if (k == "RegisterPluginDisplayName")
            inst.pluginDisplayName = sarg(a, 0);
        return {};
    }
    if (k == "SetHideParameter" || k == "SetAnimateParameter") {
        if (Parameter *p = inst.param(inst.lastRegistered)) {
            if (k == "SetHideParameter")
                p->hidden = true;
            else
                p->animatable = arg(a, 0).b();
        }
        return {};
    }
    Parameter p;
    p.name = k == "RegisterInfoText" ? QByteArray("info") : sarg(a, 0);
    if (inst.param(p.name))
        return {};
    auto label = [&] { return n > 1 ? sarg(a, 1) : QByteArray(); };
    Parameter::Range &r = p.reg;
    if (k == "RegisterParameterInt" || k == "RegisterParameterSliderInt") {
        p.kind = k == "RegisterParameterInt" ? Parameter::Int : Parameter::SliderInt;
        p.label = label();
        r.def = Value::fromInt(iarg(a, 2)); // not clamped (VSG§1.1)
        r.min = iarg(a, 3);
        r.max = iarg(a, 4);
        p.width = n > 5 ? iarg(a, 5) : 0;
    } else if (k == "RegisterParameterDouble" || k == "RegisterParameterSliderDouble") {
        p.kind = k == "RegisterParameterDouble" ? Parameter::Float : Parameter::SliderFloat;
        p.label = label();
        r.def = Value::fromDouble(double(float(darg(a, 2))));
        r.min = float(darg(a, 3));
        r.max = float(darg(a, 4));
        p.width = n > 5 ? iarg(a, 5) : 0;
    } else if (k == "RegisterParameterString") {
        p.kind = Parameter::String;
        p.label = label();
        r.def = Value::fromString(sarg(a, 2));
        p.width = iarg(a, 3);
        p.maxLength = iarg(a, 4);
        p.charset = sarg(a, 5);
    } else if (k == "RegisterParameterBool") {
        p.kind = Parameter::Bool;
        p.label = label();
        r.def = Value::fromBool(arg(a, 2).b());
    } else if (k == "RegisterParameterColor") {
        p.kind = Parameter::Color;
        p.label = label();
        // Stored as bytes, truncated (VR§5.1: 0.5 → 127; DATA 0.498039).
        const Value &c = arg(a, 2);
        auto q = [&](int i) {
            return c.kind() == VK::Color ? double(qBound(0, int(c.color()[size_t(i)] * 255.0), 255)) / 255.0 : (i == 3 ? 1.0 : 0.0);
        };
        r.def = Value::fromColor(q(0), q(1), q(2), q(3));
    } else if (k == "RegisterParameterContainer") {
        p.kind = Parameter::Container;
        p.label = label();
        r.def = Value::fromObject({});
    } else if (k == "RegisterParameterText") {
        p.kind = Parameter::Text; // (name, defText, width, height): no label
        r.def = Value::fromString(sarg(a, 1));
        p.width = iarg(a, 2);
        p.height = iarg(a, 3);
    } else if (k == "RegisterParameterImage") {
        p.kind = Parameter::Image;
        p.label = label();
        r.def = Value::fromString({});
    } else if (k == "RegisterParameterList" || k == "RegisterParameterDropDown") {
        p.kind = k == "RegisterParameterList" ? Parameter::List : Parameter::DropDown;
        p.label = label();
        r.def = Value::fromInt(iarg(a, 2));
        r.entries = stringItems(arg(a, 3));
        p.width = iarg(a, 4);
        p.height = iarg(a, 5);
    } else if (k == "RegisterParameterHList") {
        p.kind = Parameter::HList;
        p.label = label();
        r.def = Value::fromInt(iarg(a, 2));
        r.entries = stringItems(arg(a, 3));
        p.separator = sarg(a, 4);
        p.width = iarg(a, 5);
        p.height = iarg(a, 6);
    } else if (k == "RegisterParameterLabel") {
        p.kind = Parameter::Label; // the label text is its value (VSG§1.1)
        p.label = label();
        r.def = Value::fromString(p.label);
        p.width = iarg(a, 2);
        p.height = iarg(a, 3);
    } else if (k == "RegisterRadioButton") {
        p.kind = Parameter::Radio;
        p.label = label();
        r.def = Value::fromInt(iarg(a, 2));
        r.entries = stringItems(arg(a, 3));
    } else if (k == "RegisterSeparator") {
        p.kind = Parameter::Separator;
        p.label = label();
    } else if (k == "RegisterSpacer") {
        p.kind = Parameter::Spacer; // (name, pixels): no label
        p.pixels = iarg(a, 1);
    } else if (k == "RegisterFileSelector") {
        p.kind = Parameter::File;
        p.label = label();
        p.filePath = sarg(a, 2);
        p.fileName = sarg(a, 3);
        p.filter = sarg(a, 4);
        r.def = Value::fromString(p.filePath + '\\' + p.fileName); // path and file joined (VSG§1.2)
    } else if (k == "RegisterDirSelector") {
        p.kind = Parameter::Dir;
        p.label = label();
        r.def = Value::fromString(sarg(a, 2));
    } else if (k == "RegisterPushButton") {
        p.kind = Parameter::PushButton;
        p.label = label();
        p.buttonId = iarg(a, 2);
    } else if (k == "RegisterInfoText") {
        p.kind = Parameter::Info;
        r.def = Value::fromString(sarg(a, 0));
    } else {
        return {};
    }
    p.cur = p.reg;
    p.value = p.reg.def;
    inst.lastRegistered = p.name;
    // `info` is always the last entry, wherever the call is (VSG§1.1).
    if (!inst.params.isEmpty() && inst.params.last().kind == Parameter::Info && p.kind != Parameter::Info)
        inst.params.insert(inst.params.size() - 1, p);
    else
        inst.params.append(p);
    return {};
}

// SendGui* / UpdateGui* (VSG§2.1).
Value pGui(Frame &f, const MemberInfo *m, Value *a, int n)
{
    QList<Value> rest;
    for (int i = 1; i < n; ++i)
        rest << arg(a, i);
    f.inst->host->guiCall(*f.inst, m->name, n > 0 ? sarg(a, 0) : QByteArray(), rest);
    return {};
}

Value fPrintln(Frame &f, const MemberInfo *m, Value *a, int n)
{
    QByteArray text;
    if (n > 0) {
        const Value &v = arg(a, n - 1);
        const Param &par = m->params[n - 1];
        text = v.kind() == VK::Uuid ? '<' + uuidText(v) + '>' : par.type->kind == TK::Variant ? fcstr(v) : fcat(v);
    }
    f.inst->host->println(*f.inst, text);
    return {};
}

Value fSendCommand(Frame &f, const MemberInfo *, Value *a, int n)
{
    // System.SendCommand(cmd) (args[0] = System) and the deprecated global SendCommand(cmd).
    const bool unused = f.resultUnused;
    return Value::fromString(f.inst->host->model()->sendCommand(sarg(a, n - 1), !unused));
}

Value fFalse(Frame &f, const MemberInfo *m, Value *, int)
{
    f.inst->host->stubUsed(m, f.inst);
    return defaultValue(m->type); // sandbox (VR§10) and input stubs (S3)
}

// --- Json (T2) --------------------------------------------------------------------------------------
Value jMethod(Frame &, const MemberInfo *m, Value *a, int)
{
    Value &s = self(a);
    const QJsonValue j = s.kind() == VK::Json ? s.json().j : QJsonValue();
    const QByteArray &n = m->name;
    if (n == "Load") {
        QJsonParseError e;
        const QJsonDocument d = QJsonDocument::fromJson(sarg(a, 1), &e);
        if (e.error != QJsonParseError::NoError)
            return Value::fromBool(false);
        s.jsonMut().j = d.isArray() ? QJsonValue(d.array()) : QJsonValue(d.object());
        return Value::fromBool(true);
    }
    if (n == "Dump" || n == "ToString") {
        if (j.isString())
            return Value::fromString(j.toString().toUtf8());
        if (j.isObject())
            return Value::fromString(QJsonDocument(j.toObject()).toJson(QJsonDocument::Compact));
        if (j.isArray())
            return Value::fromString(QJsonDocument(j.toArray()).toJson(QJsonDocument::Compact));
        return Value::fromString(j.isDouble() ? fcstr(j.toDouble()) : j.isBool() ? QByteArray(j.toBool() ? "true" : "false") : QByteArray());
    }
    if (n == "IsArray") return Value::fromBool(j.isArray());
    if (n == "IsObject") return Value::fromBool(j.isObject());
    if (n == "IsString") return Value::fromBool(j.isString());
    if (n == "IsBoolean") return Value::fromBool(j.isBool());
    if (n == "IsDouble") return Value::fromBool(j.isDouble());
    if (n == "IsInteger") return Value::fromBool(j.isDouble() && j.toDouble() == std::trunc(j.toDouble()));
    if (n == "ToDouble") return Value::fromDouble(j.toDouble());
    if (n == "ToInteger") return Value::fromInt(j.toInt());
    if (n == "ToBoolean") return Value::fromString(j.toBool() ? "true" : "false");
    if (n == "At" || n.startsWith("Get")) {
        const QJsonValue e = n == "At" ? j.toArray().at(iarg(a, 1)) : j.toObject().value(QString::fromUtf8(sarg(a, 1)));
        if (n == "GetBoolean") return Value::fromBool(e.toBool());
        if (n == "GetDouble") return Value::fromDouble(e.toDouble());
        if (n == "GetInteger") return Value::fromInt(e.toInt());
        if (n == "GetString") return Value::fromString(e.toString().toUtf8());
        auto *b = new JsonBox;
        b->j = e;
        return Value::fromBox(VK::Json, b);
    }
    return defaultValue(m->type); // LoadFile / WriteFile: policy VR§10
}
Value jSize(Frame &, const Value &j)
{
    if (j.kind() != VK::Json)
        return Value::fromInt(0);
    return Value::fromInt(j.json().j.isArray() ? qint32(j.json().j.toArray().size()) : j.json().j.isObject() ? qint32(j.json().j.toObject().size()) : 0);
}

struct Registry {
    QHash<QByteArray, BuiltinImpl> methods; // "Class.Name"
    QHash<QByteArray, PropImpl> props;
    QHash<QByteArray, MathFn> maths;
    Registry();
};

Registry::Registry()
{
    auto g = [&](const char *n, BuiltinFn fn) { methods.insert(QByteArray("$global.") + n, {fn, false}); };
    auto mm = [&](const char *n, MathFn fn) { maths.insert(QByteArray("$global.") + n, fn); };
    mm("Sin", mSin), mm("Cos", mCos), mm("Tan", mTan), mm("Asin", mAsin), mm("Acos", mAcos), mm("Atan", mAtan);
    mm("Sinh", mSinh), mm("Cosh", mCosh), mm("Exp", mExp), mm("Log", mLog), mm("Sqrt", mSqrt), mm("Sqr", mSqr);
    mm("Abs", mAbs), mm("Floor", mFloor), mm("Ceil", mCeil), mm("Fix", mFix), mm("Int", mFloor), mm("Round", mRound);
    g("Atan2", fAtan2), g("Sign", fSign), g("Max", fMinMax), g("Min", fMinMax), g("Random", fRandom), g("GetTickCount", fTick);
    g("CVertex", fVertex), g("CColor", fColor), g("Distance", fDistance), g("Distance2", fDistance), g("AngleBetweenVectors", fAngle);
    g("Determinant", fDeterminant), g("TriangleArea", fTriangleArea), g("TriangleCenter", fTriangleCenter);
    g("PlaneLineIntersection", fPlaneLine), g("LineLineIntersection", fLineLine);
    g("Len", fLen), g("Asc", fAsc), g("Chr", fChr), g("IntToString", fIntToString), g("DoubleToString", fDoubleToString);
    g("GetCurrentTime", fCurrentTime), g("Println", fPrintln), g("SendCommand", fSendCommand);
    for (const char *n : {"GetParameterBool", "GetParameterColor", "GetParameterContainer", "GetParameterDouble", "GetParameterInt",
                          "GetParameterString"})
        g(n, pGet);
    for (const char *n : {"RegisterDirSelector", "RegisterFileSelector", "RegisterInfoText", "RegisterParameterBool",
                          "RegisterParameterColor", "RegisterParameterContainer", "RegisterParameterDouble", "RegisterParameterDropDown",
                          "RegisterParameterHList", "RegisterParameterImage", "RegisterParameterInt", "RegisterParameterLabel",
                          "RegisterParameterList", "RegisterParameterSliderDouble", "RegisterParameterSliderInt", "RegisterParameterString",
                          "RegisterParameterText", "RegisterPushButton", "RegisterRadioButton", "RegisterSeparator", "RegisterSpacer",
                          "RegisterPlugin", "RegisterPluginFolder", "RegisterPluginType", "RegisterPluginDisplayName",
                          "SetHideParameter", "SetAnimateParameter"})
        g(n, pRegister);
    for (const char *n : {"SendGuiParameterShow", "SendGuiStatus", "SendGuiParameterUpdate", "SendGuiRefresh",
                          "UpdateGuiParameterIntDefMinMax", "UpdateGuiParameterDoubleDefMinMax", "UpdateGuiParameterEntries"})
        g(n, pGui);
    for (const char *n : {"SendRemoteCommand", "TcpSend", "IsKeyDown", "IsLButtonDown", "IsMButtonDown", "IsRButtonDown", "Request"})
        g(n, fFalse);

    auto both = [&](const char *n, BuiltinFn fn, bool w) {
        methods.insert(QByteArray("String.") + n, {fn, w});
        methods.insert(QByteArray("Text.") + n, {fn, w});
    };
    both("Find", sFind, false), both("RFind", sRFind, false), both("FindFirstOf", sFindOf, false);
    both("FindLastOf", sFindOf, false), both("FindFirstNotOf", sFindOf, false), both("FindLastNotOf", sFindOf, false);
    both("GetSubstring", sGetSubstring, false), both("Left", sLeft, false), both("Right", sRight, false), both("GetChar", sGetChar, false);
    both("StartsWith", sStartsWith, false), both("EndsWith", sEndsWith, false), both("Match", sMatch, false);
    both("MakeUpper", sMakeUpper, true), both("MakeLower", sMakeLower, true), both("Trim", sTrim, true);
    both("Append", sAppend, true), both("Prepend", sPrepend, true), both("Insert", sInsert, true), both("Erase", sErase, true);
    both("EraseChar", sEraseChar, true), both("Replace", sReplace, true), both("ReplaceChar", sReplaceChar, true);
    both("PadLeft", sPad, true), both("PadRight", sPad, true), both("Split", sSplit, false), both("TclSplit", sTclSplit, false);
    both("Join", sJoin, true), both("Substitute", sSubstitute, true), both("URLEncode", sUrlEncode, true);
    both("URLDecode", sUrlDecode, true), both("AnsiToUtf8", sAnsiToUtf8, true), both("Utf8ToAnsi", sUtf8ToAnsi, true);
    props.insert("String.Length", {sLength, nullptr});
    props.insert("Text.Length", {sLength, nullptr});

    auto vm = [&](const char *n, BuiltinFn fn, bool w) { methods.insert(QByteArray("Vertex.") + n, {fn, w}); };
    vm("Norm", vNorm, false), vm("SquaredNorm", vSquaredNorm, false), vm("Normalize", vNormalize, true);
    vm("ProjectOnVector", vProjectOnVector, false), vm("ProjectOnLine", vProjectOnLine, false), vm("DistanceToLine", vDistanceToLine, false);
    vm("DistanceToPlane", vDistanceToPlane, false), vm("DistanceToPlaneSigned", vDistanceToPlane, false);
    vm("MirrorAroundVector", vMirrorAroundVector, false), vm("MirrorAroundLine", vMirrorAroundLine, false);
    vm("FaceOutputNormal", vFaceOutputNormal, false);
    props.insert("Vertex.Length", {vLength, nullptr});

    props.insert("Color.Red", {cGet<0>, cSet<0>}), props.insert("Color.Green", {cGet<1>, cSet<1>});
    props.insert("Color.Blue", {cGet<2>, cSet<2>}), props.insert("Color.Alpha", {cGet<3>, cSet<3>});
    props.insert("Color.Red8", {cGet8<0>, cSet8<0>}), props.insert("Color.Green8", {cGet8<1>, cSet8<1>});
    props.insert("Color.Blue8", {cGet8<2>, cSet8<2>}), props.insert("Color.Alpha8", {cGet8<3>, cSet8<3>});
    props.insert("Color.Rgb", {cRgb, cSetRgb});
    for (const char *n : {"GetRGB", "GetRGB8", "GetRGBA", "GetRGBA8"})
        methods.insert(QByteArray("Color.") + n, {cGetRGB, false});
    for (const char *n : {"SetRGB", "SetRGB8", "SetRGBA", "SetRGBA8"})
        methods.insert(QByteArray("Color.") + n, {cSetRGB, true});

    for (const char *n : {"Frustum", "GetDeterminant", "GetRotation", "GetRotationXYZ", "GetRotationZXY", "GetScaling", "GetScaling2",
                          "GetTranslation", "Invert", "LoadIdentity", "Ortho", "Perspective", "Rotate", "RotateX", "RotateY", "RotateZ",
                          "Scale", "Translate", "Transpose"})
        methods.insert(QByteArray("Matrix.") + n, {mMethod, true});

    props.insert("DateTime.Year", {dGet<&DateTimeBox::year>, dSet<&DateTimeBox::year>});
    props.insert("DateTime.Month", {dGet<&DateTimeBox::month>, dSet<&DateTimeBox::month>});
    props.insert("DateTime.DayOfMonth", {dGet<&DateTimeBox::day>, dSet<&DateTimeBox::day>});
    props.insert("DateTime.Hour", {dGet<&DateTimeBox::hour>, dSet<&DateTimeBox::hour>});
    props.insert("DateTime.Minute", {dGet<&DateTimeBox::minute>, dSet<&DateTimeBox::minute>});
    props.insert("DateTime.Second", {dGet<&DateTimeBox::second>, dSet<&DateTimeBox::second>});
    props.insert("DateTime.DayOfWeek", {dGet<&DateTimeBox::dayOfWeek>, dSet<&DateTimeBox::dayOfWeek>});
    props.insert("DateTime.DayOfYear", {dGet<&DateTimeBox::dayOfYear>, dSet<&DateTimeBox::dayOfYear>});
    props.insert("DateTime.TotalSeconds", {dTotal, dSetTotal});
    methods.insert("DateTime.Normalize", {dNormalize, true});
    methods.insert("DateTime.ToString", {dToString, false});

    props.insert("Uuid.String", {uString, nullptr}), props.insert("Uuid.FullString", {uFull, nullptr});
    methods.insert("Uuid.GenerateNewUuid", {uGenerate, true});

    props.insert("Array.Size", {aSize, aSetSize}), props.insert("Array.UBound", {aUBound, nullptr});
    props.insert("Array.LBound", {aLBound, nullptr});
    methods.insert("Array.Push", {aPush, true}), methods.insert("Array.Pop", {aPop, true}), methods.insert("Array.Clear", {aClear, true});
    methods.insert("Array.Insert", {aInsert, true}), methods.insert("Array.Erase", {aErase, true}), methods.insert("Array.Sort", {aSort, true});

    props.insert("StringMap.Size", {smSize, nullptr});
    for (const char *n : {"Clear", "ContainsKey", "DeleteKey", "GetKeys"})
        methods.insert(QByteArray("StringMap.") + n, {smMethod, true});

    for (const char *n : {"ContainsKey", "CreateKey", "DeleteKey", "GetKeys", "RegisterChangedCallback", "UnregisterChangedCallback",
                          "SetValueDelayed", "SaveToDb", "LoadFromDb", "SaveToDbAsync", "LoadFromDbAsync"})
        methods.insert(QByteArray("SharedMemory.") + n, {shmMethod, false});

    props.insert("Base.VizId", {bVizId, nullptr});
    props.insert("Base.Valid", {bValid, nullptr});

    props.insert("Json.Size", {jSize, nullptr});
    for (const char *n : {"At", "Dump", "GetBoolean", "GetDouble", "GetInteger", "GetString", "IsArray", "IsBoolean", "IsDouble",
                          "IsInteger", "IsObject", "IsString", "Load", "LoadFile", "ToBoolean", "ToDouble", "ToInteger", "ToString",
                          "WriteFile"})
        methods.insert(QByteArray("Json.") + n, {jMethod, true});

    methods.insert("System.SendCommand", {fSendCommand, false});
}

const Registry &registry()
{
    static const Registry r;
    return r;
}

} // namespace

QByteArray utf8Chr(qint32 cp)
{
    QByteArray r;
    const quint32 c = quint32(cp);
    if (c < 0x80) {
        r += char(c);
    } else if (c < 0x800) {
        r += char(0xC0 | (c >> 6));
        r += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        r += char(0xE0 | (c >> 12));
        r += char(0x80 | ((c >> 6) & 0x3F));
        r += char(0x80 | (c & 0x3F));
    } else {
        r += char(0xF0 | ((c >> 18) & 0x07));
        r += char(0x80 | ((c >> 12) & 0x3F));
        r += char(0x80 | ((c >> 6) & 0x3F));
        r += char(0x80 | (c & 0x3F));
    }
    return r;
}

qint32 utf8Asc(const QByteArray &s)
{
    if (s.isEmpty())
        return 0;
    const uchar c = uchar(s[0]);
    auto cont = [&](int i) { return i < s.size() ? (uchar(s[i]) & 0x3F) : 0; };
    if (c < 0x80)
        return c;
    if ((c & 0xE0) == 0xC0)
        return ((c & 0x1F) << 6) | cont(1);
    if ((c & 0xF0) == 0xE0)
        return ((c & 0x0F) << 12) | (cont(1) << 6) | cont(2);
    if ((c & 0xF8) == 0xF0)
        return ((c & 0x07) << 18) | (cont(1) << 12) | (cont(2) << 6) | cont(3);
    return c;
}

const BuiltinImpl *builtinImpl(const MemberInfo *m)
{
    const auto &r = registry().methods;
    auto it = r.constFind(m->qualified);
    return it == r.cend() ? nullptr : &*it;
}

const PropImpl *propImpl(const MemberInfo *m)
{
    const auto &r = registry().props;
    auto it = r.constFind(m->qualified);
    return it == r.cend() ? nullptr : &*it;
}

MathFn mathImpl(const MemberInfo *m)
{
    return registry().maths.value(m->qualified);
}

} // namespace obc::vs
