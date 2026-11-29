#include "Templates.h"

#ifndef OBC_ENGINE_DATA
#include "OwnTemplates.h"
#endif

#include "codec/BlockFraming.h"
#include "codec/VdbFile.h"

#include <QFile>

// Resources of a static library are registered explicitly.
static void initNativeResources()
{
    Q_INIT_RESOURCE(native);
#ifdef OBC_ENGINE_DATA
    Q_INIT_RESOURCE(native_engine);
#endif
}

namespace obc::native {

namespace {

const codec::Element *findContainer(const codec::Element &e, const QByteArray &name)
{
    if (e.id == 0x0300) {
        if (const codec::Element *n = e.child(0x0317); n && n->payload().mid(2) == name)
            return &e;
    }
    for (const codec::Element &k : e.children)
        if (const codec::Element *f = findContainer(k, name))
            return f;
    return nullptr;
}

} // namespace

Templates::Templates()
{
    initNativeResources();
#ifndef OBC_ENGINE_DATA
    // OBC's own templates, built in memory once per process (OwnTemplates.cpp).
    static const own::TemplateSet set = own::buildTemplates();
    m_v4 = set.v4;
    m_v3 = set.v3;
    m_image = set.image;
    m_material = set.material;
    m_parts = set.parts;
    m_partsDocs = set.partsDocs;
    m_valid = m_v4.unit("Data") && m_v3.unit("Data");
    if (!m_valid)
        m_error = QStringLiteral("own templates could not be built");
#else
    m_valid = load(QStringLiteral(":/obcnative/tpl_v4.vdb"), &m_v4) && load(QStringLiteral(":/obcnative/tpl_v3.vdb"), &m_v3);
    load(QStringLiteral(":/obcnative/img_template.vdb"), &m_image);
    load(QStringLiteral(":/obcnative/mat_template.vdb"), &m_material);
    for (const QString &p : {QStringLiteral("parts_v4"), QStringLiteral("parts_v3"), QStringLiteral("parts_v3b"), QStringLiteral("parts_ext")}) {
        codec::AssetItem it;
        if (!load(QStringLiteral(":/obcnative/%1.vdb").arg(p), &it))
            continue;
        if (const codec::AssetUnit *u = it.unit("Data")) {
            const codec::UnframeResult d = u->decoded();
            codec::ParseResult pr = codec::ElementStream::parse(d.raw);
            if (pr.ok)
                m_partsDocs.insert(p, std::move(pr.root));
        }
        m_parts.insert(p, it);
    }
#endif
}

bool Templates::load(const QString &resource, codec::AssetItem *out)
{
    QFile f(resource);
    if (!f.open(QIODevice::ReadOnly)) {
        m_error = QStringLiteral("template %1 missing").arg(resource);
        return false;
    }
    QString err;
    auto vdb = codec::VdbFile::parse(f.readAll(), &err);
    if (!vdb) {
        m_error = QStringLiteral("template %1: %2").arg(resource, err);
        return false;
    }
    *out = codec::itemFromVdb(*vdb);
    return true;
}

const codec::AssetItem *Templates::parts(const QString &name) const
{
    auto it = m_parts.find(name);
    return it == m_parts.end() ? nullptr : &*it;
}

const codec::Element *Templates::partsRoot(const QString &parts) const
{
    auto it = m_partsDocs.find(parts);
    return it == m_partsDocs.end() ? nullptr : &*it;
}

const codec::Element *Templates::partsContainer(const QString &parts, const QString &container) const
{
    auto it = m_partsDocs.find(parts);
    if (it == m_partsDocs.end())
        return nullptr;
    const QString key = parts + u'\x1f' + container;
    if (auto c = m_containerCache.constFind(key); c != m_containerCache.constEnd())
        return *c;
    const codec::Element *e = findContainer(*it, container.toUtf8());
    m_containerCache.insert(key, e);
    return e;
}

} // namespace obc::native
