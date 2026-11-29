// Shared helpers of the layout and text function modules (moved from the
// renderer's LayoutPlugins.cpp / TextPlugins.cpp, SKM§2.2): box sizes, vector
// components, and the few string operations the plugins used on QString,
// with the same semantics on UTF-8. No Qt.
#pragma once

#include <obc/plugin.h>

#include <string>
#include <string_view>
#include <vector>

namespace obc::layout {

inline double sizeOf(const OBCBox &b, int k) { return b.valid ? b.max[k] - b.min[k] : 0.0; }
inline double comp(const OBCVec3 &v, int k) { return k == 0 ? v.x : (k == 1 ? v.y : v.z); }
inline void setComp(OBCVec3 &v, int k, double x) { (k == 0 ? v.x : (k == 1 ? v.y : v.z)) = x; }

// QString::trimmed(): leading and trailing white space (QChar::isSpace) removed.
std::string_view trimmed(std::string_view s);
bool isBlank(std::string_view s); // trimmed().isEmpty()
// QString::startsWith(prefix, Qt::CaseInsensitive) for an ASCII prefix.
bool startsWithNoCase(std::string_view s, std::string_view prefix);
// QString::toDouble() (C locale, surrounding white space ignored).
bool toDouble(std::string_view s, double *out);
// QString::number(v, 'g', precision).
void appendNumber(std::string &out, double v, int precision);
// Every occurrence of `what` replaced (QString::replace).
void replaceAll(std::string &s, std::string_view what, std::string_view with);

} // namespace obc::layout
