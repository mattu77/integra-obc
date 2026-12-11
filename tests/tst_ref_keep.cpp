// The references of a scene survive load → save (format/scene-data.md §3.4,
// native NP§2.4): every `<0004 [i]>` holder resolves to the same asset after a
// save as before it, wherever it sits — V4 text font faces (`20F4` key 2,
// S§8.6), classic textures, holders OBC does not decode — and a reference the
// scene was loaded with is dropped only when it is unused and every loaded
// reference is an asset of a kind whose holders OBC decodes. Also: a V4 text copied into another
// scene keeps its face, and a material definition asset carries its texture
// images in its own link list. Synthetic scenes and assets made here only.
#include "native/AssetStore.h"
#include "native/Commands.h"
#include "native/Elements.h"
#include "native/Interpreter.h"
#include "native/Runtime.h"

#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"

#include <QGuiApplication>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

using namespace obc;
using namespace obc::native;
using namespace obc::native::el;

namespace {

const QString kFolder = QStringLiteral("/ref-keep");

struct Session {
    std::shared_ptr<MemoryAssetStore> store;
    Interpreter in;
    ClientContext client;

    explicit Session(std::shared_ptr<MemoryAssetStore> s) : store(std::move(s)) { in.setAssetStore(store); }
    QString run(const QString &command) { return in.run(command, client).wire(command); }
    QString payload(const QString &command) { return in.run(command, client).payload; }
};

codec::AssetId idOf(const QString &uuid)
{
    bool ok = false;
    const codec::AssetId id = codec::AssetId::parse(uuid, &ok);
    return ok ? id : codec::AssetId();
}

QString addImage(MemoryAssetStore &store, Runtime &rt, const QString &name, QRgb color)
{
    QImage picture(8, 8, QImage::Format_RGBA8888);
    picture.fill(QColor::fromRgba(color));
    auto item = importImageItem(rt, picture, name);
    if (!item)
        return {};
    item->id = codec::AssetId::createRandom();
    store.put(*item, kFolder);
    return item->id.toEngineString(true);
}

// A font face asset (asset-data.md §5.2) of its own: the `20F1` table, no font file.
QString addFace(MemoryAssetStore &store, const QByteArray &name)
{
    auto kv = [](quint32 key, const QByteArray &value) {
        codec::Element e(0x0007);
        e.appendPayload(u32Bytes(key));
        e.appendChild(codec::Element::leaf(0x0410, value));
        return e;
    };
    codec::Element t(0x20F1);
    t.appendChild(kv(1, u32Bytes(0)));
    t.appendChild(kv(3, stringBytes(QString::fromLatin1(name))));
    t.appendChild(kv(4, stringBytes(QStringLiteral("Book"))));
    codec::Element root;
    root.appendChild(std::move(t));
    codec::AssetItem face;
    face.id = codec::AssetId::createRandom();
    face.type = 321;
    face.name = name;
    codec::AssetUnit u;
    u.attributes = {"Data"};
    face.units.append(u);
    face.setUnitStream("Data", codec::ElementStream::serialize(root));
    store.put(face, kFolder);
    return face.id.toEngineString(true);
}

codec::Element dataOf(const codec::AssetItem &item)
{
    const codec::AssetUnit *u = item.unit("Data");
    return u ? codec::ElementStream::parse(u->decoded().raw).root : codec::Element();
}

const codec::Element *containerNamed(const codec::Element *e, const QString &name)
{
    for (const codec::Element &k : e->children) {
        if (k.id == 0x0300 && getString(kid(&k, 0x0317)) == name)
            return &k;
        if (const codec::Element *f = containerNamed(&k, name))
            return f;
    }
    return nullptr;
}

// The asset ids of the `<0004 [i]>` leaves under `e` whose parent is `parentId` (0: any).
void refsUnder(const codec::Element *e, const QList<codec::AssetId> &list, quint16 parentId, QList<codec::AssetId> &out)
{
    for (const codec::Element &k : e->children) {
        if (k.id == 0x0004 && k.children.empty() && k.payloadSize() == 4 && (!parentId || e->id == parentId)) {
            const quint32 i = getU32(&k);
            out.append(i < quint32(list.size()) ? list[int(i)] : codec::AssetId());
        }
        refsUnder(&k, list, parentId, out);
    }
}

QList<codec::AssetId> refsOf(const codec::AssetItem &item, const QString &container, quint16 parentId)
{
    const codec::Element root = dataOf(item);
    const codec::Element *c = containerNamed(&root, container);
    QList<codec::AssetId> out;
    if (c)
        refsUnder(c, item.referenceIds(), parentId, out);
    return out;
}

// The faces a V4 text lists (20F4 key 2, S§8.6) are the 0004 leaves under a `2005`.
QList<codec::AssetId> facesOf(const codec::AssetItem &item, const QString &container) { return refsOf(item, container, 0x2005); }
QList<codec::AssetId> texturesOf(const codec::AssetItem &item, const QString &container) { return refsOf(item, container, 0x078B); }

} // namespace

class TstRefKeep : public QObject
{
    Q_OBJECT

    std::shared_ptr<MemoryAssetStore> m_store;
    QString m_image1, m_image2, m_image3, m_face1, m_face2;
    QString m_saved; // the first save of fontFacesSurviveSave

    const codec::AssetItem *item(const QString &uuid)
    {
        const auto *f = m_store->file(idOf(uuid));
        return f ? &f->item : nullptr;
    }

private slots:
    void initTestCase()
    {
        m_store = std::make_shared<MemoryAssetStore>();
        m_store->addFolder(kFolder);
        Session s(m_store);
        m_image1 = addImage(*m_store, s.in.runtime(), QStringLiteral("ref_red"), qRgba(255, 0, 0, 255));
        m_image2 = addImage(*m_store, s.in.runtime(), QStringLiteral("ref_green"), qRgba(0, 255, 0, 255));
        m_image3 = addImage(*m_store, s.in.runtime(), QStringLiteral("ref_blue"), qRgba(0, 0, 255, 255));
        m_face1 = addFace(*m_store, "Ref Face One");
        m_face2 = addFace(*m_store, "Ref Face Two");
        QVERIFY(!m_image1.isEmpty() && !m_image2.isEmpty() && !m_image3.isEmpty());
    }

    // A V4 scene with a textured rectangle (its image first in the link list) and two texts of
    // two faces: the save lists the faces and every holder resolves; a load and a second save
    // (with the texture changed) keep them.
    void fontFacesSurviveSave()
    {
        {
            Session a(m_store);
            const QString sc = a.payload(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
            a.run(sc + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
            const QString img = a.payload(sc + QStringLiteral("*TREE CREATE TOP"));
            a.run(img + QStringLiteral("*NAME SET img"));
            a.run(img + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
            QVERIFY(!a.run(img + QStringLiteral("*IMAGE SET ") + m_image1).startsWith(QLatin1String("ERROR")));
            for (const auto &[name, face] : {std::pair{QStringLiteral("t1"), m_face1}, std::pair{QStringLiteral("t2"), m_face2}}) {
                const QString t = a.payload(sc + QStringLiteral("*TREE CREATE TOP"));
                a.run(t + QStringLiteral("*NAME SET ") + name);
                a.run(t + QStringLiteral("*GEOM SET BUILT_IN*GEOM*TEXT"));
                a.run(t + QStringLiteral("*GEOM*UTF8_TEXT SET Hello"));
                const QString r = a.run(t + QStringLiteral("*GEOM*EDITOR*FONT_FACE SET ") + face);
                QVERIFY2(!r.startsWith(QLatin1String("ERROR")), qPrintable(r));
            }
            m_saved = a.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/ref_keep\"").arg(sc, kFolder));
            QVERIFY2(m_saved.startsWith(u'<'), qPrintable(m_saved));
        }
        const codec::AssetItem *si = item(m_saved);
        QVERIFY(si);
        QCOMPARE(texturesOf(*si, QStringLiteral("img")), QList<codec::AssetId>{idOf(m_image1)});
        QCOMPARE(facesOf(*si, QStringLiteral("t1")), QList<codec::AssetId>{idOf(m_face1)});
        QCOMPARE(facesOf(*si, QStringLiteral("t2")), QList<codec::AssetId>{idOf(m_face2)});
        QVERIFY(si->referenceIds().contains(idOf(m_face1)) && si->referenceIds().contains(idOf(m_face2)));
        for (const codec::AssetItem::Reference &r : si->references)
            if (r.id == idOf(m_face1) || r.id == idOf(m_face2))
                QCOMPARE(int(r.type), 321);

        const QList<codec::AssetId> first = si->referenceIds(); // the store's item is replaced by the next save
        // A fresh session loads it, changes the texture and saves in place.
        Session b(m_store);
        const QString l = b.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(m_saved));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString slot = b.run(l + QStringLiteral("*TREE*$t1*GEOM*EDITOR*FONT_FACE GET"));
        QVERIFY2(slot.startsWith(u'#'), qPrintable(slot));
        QCOMPARE(b.run(slot + QStringLiteral("*UUID GET")), m_face1);
        QVERIFY(!b.run(l + QStringLiteral("*TREE*$img*IMAGE SET ") + m_image2).startsWith(QLatin1String("ERROR")));
        const QString saved = b.run(QStringLiteral("SCENE SAVE \"%1\"").arg(l));
        QVERIFY2(!saved.startsWith(QLatin1String("ERROR")), qPrintable(saved));
        const codec::AssetItem *si2 = item(m_saved);
        QVERIFY(si2);
        QCOMPARE(texturesOf(*si2, QStringLiteral("img")), QList<codec::AssetId>{idOf(m_image2)});
        QCOMPARE(facesOf(*si2, QStringLiteral("t1")), QList<codec::AssetId>{idOf(m_face1)});
        QCOMPARE(facesOf(*si2, QStringLiteral("t2")), QList<codec::AssetId>{idOf(m_face2)});
        // Every loaded reference is a known kind: the replaced image is dropped (as the engine
        // drops a replaced font), the others keep their order, the new image follows.
        QList<codec::AssetId> expected = first;
        expected.removeAll(idOf(m_image1));
        expected.append(idOf(m_image2));
        QCOMPARE(si2->referenceIds(), expected);
    }

    // A scene (as another application wrote it) with a reference held where OBC decodes
    // nothing (`078C` next to the classic texture, and a holder under an unknown element) and
    // one no holder names and that is not in the store (a missing asset of an unknown kind): after
    // load → save each holder resolves as before and nothing is dropped or moved.
    void unknownHoldersAndUnusedReferencesKept()
    {
        const codec::AssetItem *si = item(m_saved);
        QVERIFY(si);
        codec::AssetItem mod = *si;
        codec::Element root = dataOf(mod);
        // A new first entry: every index moves up by one.
        std::function<void(codec::Element &)> shift = [&](codec::Element &e) {
            for (codec::Element &k : e.children) {
                if (k.id == 0x0004 && k.children.empty() && k.payloadSize() == 4)
                    k.setPayload(u32Bytes(getU32(&k) + 1));
                if (k.id == 0x0001 && e.id == 0x0760 && k.payloadSize() >= 8) {
                    QByteArray p = k.payload();
                    p.replace(4, 4, u32Bytes(u32(p.mid(4, 4)) + 1));
                    k.setPayload(p);
                }
                shift(k);
            }
        };
        shift(root);
        codec::AssetItem::Reference extra;
        extra.id = idOf(m_image3);
        extra.type = 49;
        mod.references.prepend(extra);
        const codec::AssetId unused = codec::AssetId::createRandom(); // not in the store either
        mod.references.append({unused, QByteArray(8, '\0'), 51});
        codec::Element *c = const_cast<codec::Element *>(containerNamed(&root, QStringLiteral("img")));
        QVERIFY(c);
        codec::Element *t = path(c, {0x0322, 0x0770});
        QVERIFY(t);
        codec::Element second(0x078C);
        second.appendChild(codec::Element::leaf(0x0004, u32Bytes(0))); // → image3
        t->appendChild(std::move(second));
        codec::Element odd(0x7F01);
        odd.appendChild(codec::Element::leaf(0x0004, u32Bytes(0)));
        c->appendChild(std::move(odd));
        mod.setUnitStream("Data", codec::ElementStream::serialize(root));
        mod.id = codec::AssetId::createRandom();
        mod.name = "ref_keep_foreign";
        m_store->put(mod, kFolder);
        const QList<codec::AssetId> holdersBefore = refsOf(mod, QStringLiteral("img"), 0);
        QCOMPARE(holdersBefore.count(idOf(m_image3)), 2); // 078C and the unknown one

        Session s(m_store);
        const QString l = s.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(mod.id.toEngineString(true)));
        QVERIFY2(l.startsWith(u'#'), qPrintable(l));
        const QString out = s.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/ref_keep_resaved\"").arg(l, kFolder));
        QVERIFY2(out.startsWith(u'<'), qPrintable(out));
        const codec::AssetItem *r = item(out);
        QVERIFY(r);
        QCOMPARE(refsOf(*r, QStringLiteral("img"), 0), holdersBefore);
        QCOMPARE(refsOf(*r, QStringLiteral("img"), 0x078C), QList<codec::AssetId>{idOf(m_image3)});
        QCOMPARE(refsOf(*r, QStringLiteral("img"), 0x7F01), QList<codec::AssetId>{idOf(m_image3)});
        QCOMPARE(facesOf(*r, QStringLiteral("t1")), QList<codec::AssetId>{idOf(m_face1)});
        QCOMPARE(facesOf(*r, QStringLiteral("t2")), QList<codec::AssetId>{idOf(m_face2)});
        QCOMPARE(r->referenceIds(), mod.referenceIds()); // all kept, in place
        for (const codec::AssetItem::Reference &x : r->references)
            if (x.id == unused)
                QCOMPARE(int(x.type), 51); // not fetched: as stored
    }

    // A V4 text copied from one scene into another (TREE COPY, E§2.2) keeps its face.
    void copiedTextKeepsFace()
    {
        Session a(m_store);
        const QString src = a.run(QStringLiteral("SCENE LOAD \"%1\" -1").arg(m_saved));
        QVERIFY2(src.startsWith(u'#'), qPrintable(src));
        const QString dst = a.payload(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        a.run(dst + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        const QString img = a.payload(dst + QStringLiteral("*TREE CREATE TOP"));
        a.run(img + QStringLiteral("*NAME SET img"));
        a.run(img + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        a.run(img + QStringLiteral("*IMAGE SET ") + m_image2); // index 0 of the target
        Scene *s = a.in.runtime().scene(src.mid(1).toLongLong());
        QVERIFY(s);
        Container *k = nullptr;
        for (Container *x : a.in.runtime().preorder(*s))
            if (getString(kid(&x->get().el, 0x0317)) == QLatin1String("t1"))
                k = x;
        QVERIFY(k);
        const QString r = a.run(QStringLiteral("%1*TREE COPY #%2 %3 NEXT").arg(dst).arg(k->handle).arg(img));
        QVERIFY2(!r.startsWith(QLatin1String("ERROR")), qPrintable(r));
        const QString out = a.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/ref_keep_copy\"").arg(dst, kFolder));
        QVERIFY2(out.startsWith(u'<'), qPrintable(out));
        const codec::AssetItem *saved = item(out);
        QVERIFY(saved);
        QCOMPARE(texturesOf(*saved, QStringLiteral("img")), QList<codec::AssetId>{idOf(m_image2)});
        QCOMPARE(facesOf(*saved, QStringLiteral("t1")), QList<codec::AssetId>{idOf(m_face1)});
    }

    // A material definition asset with a texture lists the image in its own link list; assigned
    // in a scene whose list differs, the texture still names that image, and the save keeps the
    // definition by reference.
    void definitionTextureReferences()
    {
        Session a(m_store);
        const QString sc = a.payload(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        a.run(sc + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        const QString pad = a.payload(sc + QStringLiteral("*TREE CREATE TOP"));
        a.run(pad + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        a.run(pad + QStringLiteral("*IMAGE SET ") + m_image2); // index 0 here
        const QString d0 = a.payload(sc + QStringLiteral("*TREE CREATE TOP"));
        a.run(d0 + QStringLiteral("*MATERIAL_DEFINITION CREATE RenderSystemMaterialPhong"));
        const QString set = a.run(d0 + QStringLiteral("*MATERIAL_DEFINITION*COLOR SET ") + m_image1);
        QVERIFY2(!set.startsWith(QLatin1String("ERROR")), qPrintable(set));
        const QString md = a.run(d0 + QStringLiteral("*MATERIAL_DEFINITION GET")).section(u'*', 1);
        const QString mdu = a.run(QStringLiteral("MATERIAL_DEFINITION SAVE_AS \"%1\" \"%2/ref_keep_md\"").arg(md, kFolder));
        QVERIFY2(mdu.startsWith(u'<'), qPrintable(mdu));
        const codec::AssetItem *mi = item(mdu);
        QVERIFY(mi);
        QCOMPARE(mi->referenceIds(), QList<codec::AssetId>{idOf(m_image1)});
        {
            const codec::Element root = dataOf(*mi);
            QList<codec::AssetId> refs;
            refsUnder(&root, mi->referenceIds(), 0x0777, refs);
            QCOMPARE(refs, QList<codec::AssetId>{idOf(m_image1)});
        }

        // Another scene: its own image first, then the definition by reference.
        Session b(m_store);
        const QString s2 = b.payload(QStringLiteral("SCENE NEW \"\" \"\"")).section(u'*', 1);
        b.run(s2 + QStringLiteral("*RENDERENGINE_VERSION SET V4"));
        const QString q = b.payload(s2 + QStringLiteral("*TREE CREATE TOP"));
        b.run(q + QStringLiteral("*NAME SET img"));
        b.run(q + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        b.run(q + QStringLiteral("*IMAGE SET ") + m_image2);
        const QString p = b.payload(s2 + QStringLiteral("*TREE CREATE TOP"));
        b.run(p + QStringLiteral("*NAME SET P"));
        b.run(p + QStringLiteral("*GEOM SET BUILT_IN*GEOM*Rectangle"));
        QCOMPARE(b.run(p + QStringLiteral("*MATERIAL_DEFINITION SET ") + mdu), QString());
        const QString tex = b.run(p + QStringLiteral("*MATERIAL_DEFINITION*COLOR GET"));
        QVERIFY2(tex.startsWith(QLatin1String("TEXTURE_IMAGE*#")), qPrintable(tex));
        QCOMPARE(b.run(tex.section(u'*', 1) + QStringLiteral("*UUID GET")), m_image1);
        const QString out = b.run(QStringLiteral("SCENE SAVE_AS \"%1\" \"%2/ref_keep_md_scene\"").arg(s2, kFolder));
        QVERIFY2(out.startsWith(u'<'), qPrintable(out));
        const codec::AssetItem *si = item(out);
        QVERIFY(si);
        // P is saved as the reference (unedited), the image of `img` stays its texture.
        QCOMPARE(refsOf(*si, QStringLiteral("P"), 0x0410), QList<codec::AssetId>{idOf(mdu)});
        QCOMPARE(texturesOf(*si, QStringLiteral("img")), QList<codec::AssetId>{idOf(m_image2)});
    }
};

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    // Private settings, data and cache: nothing of the user's is read or written.
    QTemporaryDir home;
    for (const char *v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"})
        qputenv(v, (home.path() + u'/' + QString::fromLatin1(v)).toLocal8Bit());
    QGuiApplication app(argc, argv);
    TstRefKeep t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_ref_keep.moc"
