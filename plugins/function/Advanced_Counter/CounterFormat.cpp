#include "CounterFormat.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace obc::counter {

namespace {

void toUtf16(const std::string &in, std::u16string &out)
{
    out.clear();
    for (size_t i = 0; i < in.size();) {
        const auto c = static_cast<unsigned char>(in[i]);
        const int extra = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        char32_t cp = extra == 0 ? c : extra == 1 ? (c & 0x1F) : extra == 2 ? (c & 0x0F) : (c & 0x07);
        for (int k = 1; k <= extra && i + size_t(k) < in.size(); ++k)
            cp = (cp << 6) | (static_cast<unsigned char>(in[i + size_t(k)]) & 0x3F);
        i += size_t(extra) + 1;
        if (cp >= 0x10000) {
            out.push_back(char16_t(0xD800 + ((cp - 0x10000) >> 10)));
            out.push_back(char16_t(0xDC00 + ((cp - 0x10000) & 0x3FF)));
        } else {
            out.push_back(char16_t(cp));
        }
    }
}

void toUtf8(const std::u16string &in, std::string &out)
{
    out.clear();
    for (size_t i = 0; i < in.size(); ++i) {
        char32_t cp = in[i];
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < in.size() && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000)
            cp = 0x10000 + ((cp - 0xD800) << 10) + (in[++i] - 0xDC00);
        if (cp < 0x80) {
            out.push_back(char(cp));
        } else if (cp < 0x800) {
            out.push_back(char(0xC0 | (cp >> 6)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }
}

// QString::number(qint64).
void number(int64_t n, std::u16string &out)
{
    out.clear();
    const bool neg = n < 0;
    uint64_t u = neg ? uint64_t(0) - uint64_t(n) : uint64_t(n);
    do {
        out.push_back(char16_t(u'0' + u % 10));
        u /= 10;
    } while (u);
    if (neg)
        out.push_back(u'-');
    std::reverse(out.begin(), out.end());
}

bool isDigitChar(char16_t c) { return c >= u'0' && c <= u'9'; }

size_t count(const std::u16string &s, char16_t c) { return size_t(std::count(s.begin(), s.end(), c)); }

} // namespace

const std::string &formatCounter(const CounterFormat &f, CounterBuffers &b)
{
    toUtf16(f.mask, b.mask);
    const std::u16string &mask = b.mask;
    const size_t dotAt = mask.find(u'.');
    const bool hasDot = dotAt != std::u16string::npos;
    b.intMask.assign(mask, 0, hasDot ? dotAt : mask.size());
    if (hasDot)
        b.fracMask.assign(mask, dotAt + 1, std::u16string::npos);
    else
        b.fracMask.clear();
    const std::u16string &intMask = b.intMask, &fracMask = b.fracMask;
    const int decimals = int(count(fracMask, u'#'));

    // Round half away from zero on the (float) value (PTX§1).
    const double scaled = std::abs(f.value) * std::pow(10.0, decimals);
    const int64_t n = int64_t(std::floor(scaled + 0.5));
    number(n, b.digits);
    while (int(b.digits.size()) < decimals + 1)
        b.digits.insert(b.digits.begin(), u'0');
    b.intDigits.assign(b.digits, 0, b.digits.size() - size_t(decimals));
    b.fracDigits.assign(b.digits, b.digits.size() - size_t(decimals), std::u16string::npos);
    std::u16string &intDigits = b.intDigits;
    const std::u16string &fracDigits = b.fracDigits;
    if (intDigits == u"0" && intMask.find(u'#') == std::u16string::npos)
        intDigits.clear();
    // A leading zero is only a digit when the integer mask needs one: "0.0"
    // (0.04 with one decimal) keeps it; Cut removes unused '#' only.
    const bool negative = f.value < 0 && n != 0;
    const char16_t *sign = negative ? u"-" : (f.forcePrefix ? u"+" : u"");

    // Fraction: the '#' take the digits left to right, other characters are literals.
    std::u16string &frac = b.frac;
    frac.clear();
    size_t fi = 0;
    for (char16_t c : fracMask)
        frac += c == u'#' ? fracDigits[fi++] : c;

    // Integer part from the right: '#' takes the next digit; unused '#' follow
    // the leading-blank rule; literals stay; surplus digits go in front.
    static const char16_t fill[] = {0, u' ', u'*', u'#', u'.', u'0'}; // Cut, Blank, *, #, ., Zeros
    const char16_t lead = fill[std::clamp(f.leadingBlanks, 0, 5)];
    std::u16string &out = b.out; // built right to left, then reversed
    out.clear();
    std::vector<char> &isDigit = b.isDigit;
    isDigit.clear();
    ptrdiff_t di = ptrdiff_t(intDigits.size()) - 1;
    for (ptrdiff_t i = ptrdiff_t(intMask.size()) - 1; i >= 0; --i) {
        const char16_t c = intMask[size_t(i)];
        if (c == u'#') {
            if (di >= 0) {
                out += intDigits[size_t(di--)];
                isDigit.push_back(true);
            } else if (lead != 0) {
                out += lead;
                isDigit.push_back(lead == u'0');
            }
        } else {
            out += c;
            isDigit.push_back(false);
        }
    }
    while (di >= 0) {
        out += intDigits[size_t(di--)];
        isDigit.push_back(true);
    }
    std::reverse(out.begin(), out.end());
    std::reverse(isDigit.begin(), isDigit.end());
    // delcom: a ',' without a digit to its left is removed.
    if (f.deleteCommas) {
        std::u16string &kept = b.kept;
        kept.clear();
        bool digitSeen = false;
        for (size_t i = 0; i < out.size(); ++i) {
            if (isDigit[i])
                digitSeen = true;
            if (out[i] == u',' && !digitSeen)
                continue;
            kept += out[i];
        }
        out.swap(kept);
    }
    // The sign goes in front of the first digit [I].
    size_t first = 0;
    while (first < out.size() && !isDigitChar(out[first]))
        ++first;
    if (first == out.size()) {
        // No integer digit (a mask without '#' before the point): before the point.
        out += sign;
    } else {
        out.insert(first, sign);
    }
    if (hasDot) {
        out += u'.';
        out += frac;
    }
    // Comma separator: the mask's '.' prints as ',' and its ',' as '.' (rule 4).
    if (f.commaSeparator)
        for (char16_t &c : out) {
            if (c == u'.')
                c = u',';
            else if (c == u',')
                c = u'.';
        }
    toUtf8(out, b.utf8);
    return b.utf8;
}

} // namespace obc::counter
