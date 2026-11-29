#include "Value.h"

#include "Format.h"

namespace obc::vs {

double Value::toDouble() const
{
    switch (m_k) {
    case VK::Int:
        return m_u.i;
    case VK::Double:
        return m_u.d;
    case VK::Bool:
        return m_u.b ? 1.0 : 0.0;
    case VK::String:
        return cStrtod(str());
    case VK::Ref:
        return m_u.ref->toDouble();
    default:
        return 0;
    }
}

qint32 Value::toInt() const
{
    switch (m_k) {
    case VK::Int:
        return m_u.i;
    case VK::Double:
        return truncToInt(m_u.d);
    case VK::Bool:
        return m_u.b ? 1 : 0;
    case VK::String:
        return cAtoi(str());
    case VK::Object:
        return qint32(m_u.o.handle);
    case VK::Ref:
        return m_u.ref->toInt();
    default:
        return 0;
    }
}

bool Value::sameAs(const Value &o) const
{
    if (m_k != o.m_k)
        return false;
    switch (m_k) {
    case VK::Empty:
        return true;
    case VK::Int:
        return m_u.i == o.m_u.i;
    case VK::Double:
        return m_u.d == o.m_u.d || (m_u.d != m_u.d && o.m_u.d != o.m_u.d);
    case VK::Bool:
        return m_u.b == o.m_u.b;
    case VK::String:
        return str() == o.str();
    case VK::Vertex:
        return std::memcmp(m_u.v, o.m_u.v, sizeof m_u.v) == 0;
    case VK::Color:
        return color() == o.color();
    case VK::Matrix:
        return matrix() == o.matrix();
    case VK::Object:
        return m_u.o == o.m_u.o;
    case VK::Uuid:
        return uuid().b == o.uuid().b;
    default:
        return m_u.box == o.m_u.box;
    }
}

} // namespace obc::vs
