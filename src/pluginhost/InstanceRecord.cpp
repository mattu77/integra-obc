#include "InstanceRecord.h"

#include <QStringList>

#include <algorithm>
#include <cstring>

namespace obc::pluginhost {

InstanceRecord::InstanceRecord(const ClassRecord *cls) : m_cls(cls)
{
    const size_t n = cls->params.size();
    m_values.resize(n);
    m_texts.resize(n);
    m_utf8.resize(n);
    m_present.assign(n, 0);
    m_nodes.assign(n, OBCNode{0});
    m_nodeRev.assign(n, ~0u);
    for (auto &c : m_changed)
        c.assign((n + 63) / 64, 0);
    for (size_t i = 0; i < n; ++i)
        initValue(int(i));
    m_block.count = uint32_t(n);
    m_block.words = uint32_t((n + 63) / 64);
    m_block.revision = 0;
    m_block.values = m_values.data();
    m_block.changed = m_changed[0].data();
    m_block.nodes = m_nodes.data();
}

InstanceRecord::~InstanceRecord() = default;

void InstanceRecord::initValue(int i)
{
    const ParamInfo &p = m_cls->params[size_t(i)];
    OBCValue &v = m_values[size_t(i)];
    if (p.isColor()) {
        v.color = OBCColor{p.defColor[0], p.defColor[1], p.defColor[2], p.defColor[3]};
    } else if (p.textual()) {
        m_texts[size_t(i)] = p.defText;
        m_utf8[size_t(i)] = p.defText.toUtf8();
        v.s.ptr = m_utf8[size_t(i)].constData();
        v.s.len = uint32_t(m_utf8[size_t(i)].size());
        v.s.rev = 1;
    } else {
        v.f = p.def;
    }
    // Every declared numeric and string parameter has its default from the start
    // (PL§3.1); colours only once stored. Host-written classes start empty: a
    // value counts once the file or a write gave it (their generators' fallbacks
    // equal the declared defaults, SKM§3.2).
    // Hidden parameters outside the descriptor (2DRibbon's control points beyond
    // the recorded 50) count once written, as undeclared names did.
    const bool beyondDescriptor = (p.flags & OBC_PF_HIDDEN) && (p.flags & OBC_PF_NOT_IN_DESCRIPTOR);
    m_present[size_t(i)] = !m_cls->rawHostWrites() && !beyondDescriptor && (p.numeric() || p.textual()) ? 1 : 0;
}

const OBCParamBlock *InstanceRecord::block(ChangeSet set)
{
    m_block.changed = m_changed[size_t(set)].data();
    return &m_block;
}

void InstanceRecord::clearChanged(ChangeSet set)
{
    std::fill(m_changed[size_t(set)].begin(), m_changed[size_t(set)].end(), 0);
}

void InstanceRecord::markChanged(int i)
{
    for (auto &c : m_changed)
        c[size_t(i) / 64] |= 1ull << (size_t(i) % 64);
}

double InstanceRecord::number(const QString &name) const
{
    const int i = m_cls->paramIndex(name);
    return number(name, i >= 0 ? m_cls->params[size_t(i)].def : 0.0);
}

double InstanceRecord::number(const QString &name, double fallback) const
{
    const int i = m_cls->paramIndex(name);
    if (i >= 0 && m_cls->params[size_t(i)].numeric() && m_present[size_t(i)])
        return m_values[size_t(i)].f;
    return m_extraNum.value(name, fallback);
}

bool InstanceRecord::hasNumber(const QString &name) const
{
    const int i = m_cls->paramIndex(name);
    if (i >= 0 && m_cls->params[size_t(i)].numeric() && m_present[size_t(i)])
        return true;
    return m_extraNum.contains(name);
}

QString InstanceRecord::text(const QString &name) const
{
    const int i = m_cls->paramIndex(name);
    if (i >= 0 && m_cls->params[size_t(i)].textual())
        return m_present[size_t(i)] ? m_texts[size_t(i)] : m_cls->params[size_t(i)].defText;
    return m_extraText.value(name, i >= 0 ? m_cls->params[size_t(i)].defText : QString());
}

bool InstanceRecord::hasText(const QString &name) const
{
    const int i = m_cls->paramIndex(name);
    if (i >= 0 && m_cls->params[size_t(i)].textual() && m_present[size_t(i)])
        return true;
    return m_extraText.contains(name);
}

std::array<float, 4> InstanceRecord::color(const QString &name, std::array<float, 4> fallback) const
{
    const int i = m_cls->paramIndex(name);
    if (i >= 0 && m_cls->params[size_t(i)].isColor() && m_present[size_t(i)])
        return colorAt(i);
    return m_extraColor.value(name, fallback);
}

void InstanceRecord::setNumberAt(int i, double v)
{
    m_values[size_t(i)].f = v;
    m_present[size_t(i)] = 1;
    markChanged(i);
}

void InstanceRecord::setColorAt(int i, std::array<float, 4> c)
{
    m_values[size_t(i)].color = OBCColor{c[0], c[1], c[2], c[3]};
    m_present[size_t(i)] = 1;
    markChanged(i);
}

void InstanceRecord::setTextAt(int i, const QString &v)
{
    m_texts[size_t(i)] = v;
    m_utf8[size_t(i)] = v.toUtf8();
    OBCValue &val = m_values[size_t(i)];
    val.s.ptr = m_utf8[size_t(i)].constData();
    val.s.len = uint32_t(m_utf8[size_t(i)].size());
    ++val.s.rev;
    m_present[size_t(i)] = 1;
    markChanged(i);
}

void InstanceRecord::setTextAtUtf8(int i, const char *ptr, size_t len)
{
    setTextAt(i, QString::fromUtf8(ptr, qsizetype(len)));
}

bool InstanceRecord::setExtraNumber(const QString &name, double v)
{
    const auto it = m_extraNum.constFind(name);
    if (it != m_extraNum.cend() && *it == v)
        return false;
    m_extraNum.insert(name, v);
    return true;
}

void InstanceRecord::setExtraText(const QString &name, const QString &v)
{
    m_extraText.insert(name, v);
}

void InstanceRecord::setExtraColor(const QString &name, std::array<float, 4> c)
{
    m_extraColor.insert(name, c);
}

void InstanceRecord::setResolvedNode(int i, OBCNode n)
{
    m_nodes[size_t(i)] = n;
    m_nodeRev[size_t(i)] = m_values[size_t(i)].s.rev;
}

QByteArray InstanceRecord::fingerprint() const
{
    QHash<QString, double> num = m_extraNum;
    QHash<QString, std::array<float, 4>> col = m_extraColor;
    QHash<QString, QString> txt = m_extraText;
    for (size_t i = 0; i < m_cls->params.size(); ++i) {
        if (!m_present[i])
            continue;
        const ParamInfo &p = m_cls->params[i];
        if (p.numeric())
            num.insert(p.name, m_values[i].f);
        else if (p.isColor())
            col.insert(p.name, colorAt(int(i)));
        else if (p.textual())
            txt.insert(p.name, m_texts[i]);
    }
    QByteArray out;
    QStringList keys = num.keys();
    keys.sort();
    for (const QString &k : keys) {
        const double v = num.value(k);
        out += k.toUtf8() + '=' + QByteArray(reinterpret_cast<const char *>(&v), sizeof v) + ';';
    }
    keys = col.keys();
    keys.sort();
    for (const QString &k : keys) {
        const auto c = col.value(k);
        out += k.toUtf8() + '=' + QByteArray(reinterpret_cast<const char *>(c.data()), sizeof c) + ';';
    }
    keys = txt.keys();
    keys.sort();
    for (const QString &k : keys)
        out += k.toUtf8() + '=' + txt.value(k).toUtf8() + '\x1f';
    return out;
}

bool InstanceRecord::sameValues(const InstanceRecord &o) const
{
    return m_cls == o.m_cls && fingerprint() == o.fingerprint();
}

uint64_t InstanceRecord::valuesHash() const
{
    uint64_t h = 1469598103934665603ull ^ m_cls->handle;
    auto mix = [&h](const void *data, size_t n) {
        const auto *b = static_cast<const unsigned char *>(data);
        for (size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    };
    for (size_t i = 0; i < m_values.size(); ++i) {
        const ParamInfo &p = m_cls->params[i];
        if (p.textual())
            mix(m_utf8[i].constData(), size_t(m_utf8[i].size()));
        else if (p.isColor())
            mix(&m_values[i].color, sizeof(OBCColor));
        else
            mix(&m_values[i].f, sizeof(double));
        mix(&m_present[i], 1);
    }
    return h;
}

bool InstanceRecord::sameBlockValues(const InstanceRecord &o) const
{
    if (m_cls != o.m_cls)
        return false;
    for (size_t i = 0; i < m_values.size(); ++i) {
        const ParamInfo &p = m_cls->params[i];
        if (m_present[i] != o.m_present[i])
            return false;
        if (p.textual()) {
            if (m_utf8[i] != o.m_utf8[i])
                return false;
        } else if (p.isColor()) {
            if (std::memcmp(&m_values[i].color, &o.m_values[i].color, sizeof(OBCColor)) != 0)
                return false;
        } else if (std::memcmp(&m_values[i].f, &o.m_values[i].f, sizeof(double)) != 0) {
            return false;
        }
    }
    return true;
}

} // namespace obc::pluginhost
