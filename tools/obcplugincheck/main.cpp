// obc-plugin-check: checks plugin bundles (specs/plugins/sdk/build.md SKB§8).
//
//   obc-plugin-check <bundle>... [--json] [--load] [--catalog <catalog.json>]
//                    [--render <scene.vdb> -o <out.png>]
//   obc-plugin-check <bundle>... --describe
//
// Manifest validation, the platform binary, exported symbols (exactly the
// three entry points), forbidden dependencies (Qt, GL / Vulkan loaders, X11 /
// Win32 UI libraries); --load loads each bundle into a minimal host, compares
// the registered classes with the manifest and prints every class's
// descriptor; --catalog compares descriptors, display names, folders and
// engine tags with a recorded catalogue (SKT A5); --render renders a scene with
// the bundles on the plugin path; --describe loads the bundles and prints their
// classes and parameters as JSON (the plugin reference of the user manual is
// made from it: tools/manual/plugin-reference.py). Exit status 1 on any error;
// warnings (name collisions, missing icons) do not fail.
#include "render/AssetLibrary.h"
#include "render/Plugin.h"
#include "render/Renderer.h"
#include "render/SceneEvaluator.h"

#include "pluginhost/Conformance.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <cstring>
#include <vector>

using namespace obc;

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

// The dynamic symbols a module defines and the libraries it needs (ELF64).
struct ElfInfo {
    bool ok = false;
    QString error;
    QStringList exports, needed;
};

struct Bytes {
    std::vector<unsigned char> data;
    qsizetype size() const { return qsizetype(data.size()); }
    unsigned char operator[](size_t i) const { return data[i]; }
};

template<typename T> bool readAt(const Bytes &f, quint64 off, T *out)
{
    if (off + sizeof(T) > quint64(f.data.size()))
        return false;
    std::memcpy(out, f.data.data() + off, sizeof(T));
    return true;
}

ElfInfo readElf(const QString &path)
{
    ElfInfo info;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        info.error = file.errorString();
        return info;
    }
    const QByteArray raw = file.readAll();
    Bytes f;
    f.data.assign(raw.cbegin(), raw.cend());
    static const unsigned char magic[4] = {0x7f, 'E', 'L', 'F'};
    if (f.size() < 64 || std::memcmp(f.data.data(), magic, 4) != 0 || f[4] != 2 || f[5] != 1) {
        info.error = QStringLiteral("not a 64-bit little-endian ELF file");
        return info;
    }
    quint64 shoff = 0;
    quint16 shentsize = 0, shnum = 0;
    readAt(f, 0x28, &shoff);
    readAt(f, 0x3A, &shentsize);
    readAt(f, 0x3C, &shnum);
    struct Section {
        quint32 type = 0, link = 0;
        quint64 offset = 0, size = 0, entsize = 0;
    };
    QList<Section> sections;
    for (quint16 i = 0; i < shnum; ++i) {
        const quint64 at = shoff + quint64(i) * shentsize;
        Section s;
        readAt(f, at + 4, &s.type);
        readAt(f, at + 24, &s.offset);
        readAt(f, at + 32, &s.size);
        readAt(f, at + 40, &s.link);
        readAt(f, at + 56, &s.entsize);
        sections.append(s);
    }
    auto str = [&](const Section &strtab, quint32 off) {
        const quint64 at = strtab.offset + off;
        if (at >= quint64(f.size()))
            return QString();
        const auto *p = reinterpret_cast<const char *>(f.data.data() + at);
        return QString::fromLatin1(p, qsizetype(strnlen(p, f.data.size() - at)));
    };
    for (const Section &s : sections) {
        if (s.type == 11 && s.entsize && s.link < quint32(sections.size())) { // SHT_DYNSYM
            const Section &strtab = sections[s.link];
            for (quint64 k = 1; k < s.size / s.entsize; ++k) {
                const quint64 at = s.offset + k * s.entsize;
                quint32 name = 0;
                quint8 infoByte = 0, other = 0;
                quint16 shndx = 0;
                readAt(f, at, &name);
                readAt(f, at + 4, &infoByte);
                readAt(f, at + 5, &other);
                readAt(f, at + 6, &shndx);
                const int bind = infoByte >> 4, type = infoByte & 0xf;
                if (shndx != 0 && (bind == 1 || bind == 2) && (other & 3) == 0 && type != 3 /* section */)
                    info.exports << str(strtab, name);
            }
        }
        if (s.type == 6 && s.link < quint32(sections.size())) { // SHT_DYNAMIC
            const Section &strtab = sections[s.link];
            for (quint64 at = s.offset; at + 16 <= s.offset + s.size; at += 16) {
                qint64 tag = 0;
                quint64 val = 0;
                readAt(f, at, &tag);
                readAt(f, at + 8, &val);
                if (tag == 0)
                    break;
                if (tag == 1) // DT_NEEDED
                    info.needed << str(strtab, quint32(val));
            }
        }
    }
    info.exports.sort();
    info.ok = true;
    return info;
}

bool forbiddenDependency(const QString &lib)
{
    static const QStringList bad{QStringLiteral("libQt"), QStringLiteral("libGL"), QStringLiteral("libEGL"), QStringLiteral("libvulkan"),
                                 QStringLiteral("libX11"), QStringLiteral("libxcb"), QStringLiteral("libwayland"), QStringLiteral("Qt6"),
                                 QStringLiteral("opengl32"), QStringLiteral("user32"), QStringLiteral("gdi32"), QStringLiteral("d3d"),
                                 QStringLiteral("vulkan-1")};
    for (const QString &b : bad)
        if (lib.startsWith(b, Qt::CaseInsensitive))
            return true;
    return false;
}

struct Report {
    QString bundle;
    QStringList errors, warnings, notes;
    QJsonObject json() const
    {
        return QJsonObject{{QStringLiteral("bundle"), bundle},
                           {QStringLiteral("errors"), QJsonArray::fromStringList(errors)},
                           {QStringLiteral("warnings"), QJsonArray::fromStringList(warnings)},
                           {QStringLiteral("notes"), QJsonArray::fromStringList(notes)}};
    }
};

void checkStatic(const QString &bundle, Report &r, QStringList *classes)
{
    QFile f(bundle + QStringLiteral("/manifest.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        r.errors << QStringLiteral("no manifest.json");
        return;
    }
    QJsonParseError pe;
    const QJsonObject m = QJsonDocument::fromJson(f.readAll(), &pe).object();
    if (pe.error != QJsonParseError::NoError) {
        r.errors << QStringLiteral("manifest.json: %1").arg(pe.errorString());
        return;
    }
    for (const char *key : {"id", "name", "version", "abi"})
        if (m.value(QLatin1String(key)).toString().isEmpty())
            r.errors << QStringLiteral("manifest.json: \"%1\" missing").arg(QLatin1String(key));
    if (m.value(QLatin1String("obcPlugin")).toInt() != 1)
        r.errors << QStringLiteral("manifest.json: obcPlugin must be 1");
    if (m.value(QLatin1String("abi")).toString().split(u'.').value(0) != QString::number(OBC_PLUGIN_ABI_MAJOR))
        r.errors << QStringLiteral("manifest.json: ABI %1, this SDK is %2.%3").arg(m.value(QLatin1String("abi")).toString()).arg(OBC_PLUGIN_ABI_MAJOR).arg(OBC_PLUGIN_ABI_MINOR);
    if (QFileInfo(bundle).completeBaseName() != m.value(QLatin1String("name")).toString())
        r.warnings << QStringLiteral("the bundle directory is not named after the module (%1)").arg(m.value(QLatin1String("name")).toString());
    for (const QJsonValue &c : m.value(QLatin1String("classes")).toArray()) {
        const QJsonObject o = c.toObject();
        *classes << o.value(QLatin1String("kind")).toString() + u':' + o.value(QLatin1String("name")).toString();
        const QString icon = o.value(QLatin1String("icon")).toString();
        if (icon.isEmpty())
            r.warnings << QStringLiteral("class %1 has no icon (the kind's fallback is shown)").arg(o.value(QLatin1String("name")).toString());
        else if (!QFileInfo::exists(bundle + u'/' + icon))
            r.errors << QStringLiteral("icon %1 missing").arg(icon);
    }
    if (classes->isEmpty())
        r.errors << QStringLiteral("manifest.json: no classes");
    const QJsonObject bins = m.value(QLatin1String("binaries")).toObject();
    if (bins.isEmpty())
        r.errors << QStringLiteral("manifest.json: no binaries");
    for (auto it = bins.begin(); it != bins.end(); ++it) {
        const QString bin = bundle + u'/' + it.value().toString();
        if (!QFileInfo::exists(bin)) {
            r.errors << QStringLiteral("binary for %1 missing: %2").arg(it.key(), it.value().toString());
            continue;
        }
        if (!it.key().startsWith(QLatin1String("linux-"))) {
            r.notes << QStringLiteral("%1: symbols not checked on this platform").arg(it.key());
            continue;
        }
        const ElfInfo e = readElf(bin);
        if (!e.ok) {
            r.errors << QStringLiteral("%1: %2").arg(it.value().toString(), e.error);
            continue;
        }
        const QStringList want{QStringLiteral("obc_plugin_abi"), QStringLiteral("obc_plugin_exit"), QStringLiteral("obc_plugin_init")};
        if (!e.exports.contains(QStringLiteral("obc_plugin_abi")) || !e.exports.contains(QStringLiteral("obc_plugin_init")))
            r.errors << QStringLiteral("%1: the entry points are not exported").arg(it.value().toString());
        for (const QString &s : e.exports)
            if (!want.contains(s))
                r.errors << QStringLiteral("%1 exports %2 (only the three entry points may be exported)").arg(it.value().toString(), s);
        for (const QString &lib : e.needed)
            if (forbiddenDependency(lib))
                r.errors << QStringLiteral("%1 depends on %2").arg(it.value().toString(), lib);
        r.notes << QStringLiteral("%1: exports %2; needs %3").arg(it.key(), e.exports.join(u' '), e.needed.join(u' '));
    }
}

// One class as JSON for --describe: names, folder, pipelines and the parameters
// the editor shows (those of the descriptor).
QJsonObject describeClass(const pluginhost::ModuleRecord &m, const pluginhost::ClassRecord &c)
{
    auto engineList = [](uint32_t bits) {
        QJsonArray a;
        if (bits & OBC_ENGINE_V3)
            a.append(QStringLiteral("V3"));
        if (bits & OBC_ENGINE_V4)
            a.append(QStringLiteral("V4"));
        return a;
    };
    QJsonArray params;
    if (!(c.flags & OBC_CLASS_NO_DESCRIPTOR)) {
        for (const pluginhost::ParamInfo &p : c.params) {
            if (!p.inDescriptor())
                continue;
            QJsonObject o{{QStringLiteral("name"), p.name},
                          {QStringLiteral("label"), p.label},
                          {QStringLiteral("type"), pluginhost::paramTypeName(p.type)},
                          {QStringLiteral("hidden"), bool(p.flags & OBC_PF_HIDDEN)},
                          {QStringLiteral("readOnly"), bool(p.flags & OBC_PF_GUI_READONLY)}};
            if (p.numeric()) {
                o.insert(QStringLiteral("default"), p.def);
                if (p.hasRange()) {
                    o.insert(QStringLiteral("min"), p.min);
                    o.insert(QStringLiteral("max"), p.max);
                }
            }
            if (p.isColor())
                o.insert(QStringLiteral("default"), QJsonArray{p.defColor[0], p.defColor[1], p.defColor[2], p.defColor[3]});
            if (p.textual() || p.type == OBC_PARAM_INFO)
                o.insert(QStringLiteral("defaultText"), p.defText);
            if (!p.items.isEmpty())
                o.insert(QStringLiteral("items"), QJsonArray::fromStringList(p.items));
            params.append(o);
        }
    }
    return QJsonObject{{QStringLiteral("module"), m.name},
                       {QStringLiteral("moduleId"), m.id},
                       {QStringLiteral("version"), m.version},
                       {QStringLiteral("description"), m.description},
                       {QStringLiteral("kind"), pluginhost::kindName(c.kind)},
                       {QStringLiteral("name"), c.name},
                       {QStringLiteral("displayName"), c.displayName},
                       {QStringLiteral("folder"), c.folder},
                       {QStringLiteral("info"), c.info},
                       {QStringLiteral("hiddenClass"), bool(c.flags & OBC_CLASS_HIDDEN)},
                       {QStringLiteral("engines"), engineList(c.enginesListed)},        // listed in (none: every)
                       {QStringLiteral("enginesEffective"), engineList(c.enginesEffective)}, // acts in (none: every)
                       {QStringLiteral("parameters"), params}};
}

} // namespace

int main(int argc, char **argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    if (args.contains(QStringLiteral("--help")) || args.contains(QStringLiteral("-h"))) {
        QTextStream(stdout)
            << "Usage: obc-plugin-check <bundle>... [options]\n"
               "Checks OBC plugin bundles (<Name>.obcplugin) before they are shipped: the manifest, the\n"
               "platform binary, its exported symbols and the libraries it needs. Exit status 1 on any\n"
               "error; warnings do not fail.\n"
               "\n"
               "Options:\n"
               "  --json                     print the reports as JSON\n"
               "  --load                     also load each bundle and print every class and parameter\n"
               "  --describe                 load the bundles and print their classes and parameters as JSON\n"
               "  --catalog <catalog.json>   compare the classes with a recorded catalogue\n"
               "  --render <scene> -o <png>  render a scene with the bundles on the plugin path\n"
               "  -h, --help                 this help\n";
        return 0;
    }
    auto option = [&args](const QString &name) {
        const qsizetype i = args.indexOf(name);
        if (i < 0 || i + 1 >= args.size())
            return QString();
        const QString v = args[i + 1];
        args.remove(i, 2);
        return v;
    };
    const bool json = args.removeAll(QStringLiteral("--json")) > 0;
    const bool describe = args.removeAll(QStringLiteral("--describe")) > 0;
    const bool load = describe || args.removeAll(QStringLiteral("--load")) > 0;
    const QString catalogPath = option(QStringLiteral("--catalog"));
    const QString scene = option(QStringLiteral("--render"));
    const QString output = option(QStringLiteral("-o"));
    if (args.isEmpty()) {
        QTextStream(stderr) << "usage: obc-plugin-check <bundle>... [--json] [--load] [--catalog <catalog.json>] [--render <scene> -o <png>]\n"
                               "       obc-plugin-check <bundle>... --describe\n";
        return 2;
    }
    QList<Report> reports;
    QStringList bundles;
    QHash<QString, QStringList> manifestClasses;
    for (const QString &a : args) {
        Report r;
        r.bundle = QDir(a).absolutePath();
        QStringList classes;
        checkStatic(r.bundle, r, &classes);
        manifestClasses.insert(QDir(r.bundle).canonicalPath(), classes);
        bundles << r.bundle;
        reports << r;
    }
    if (load || !catalogPath.isEmpty() || !scene.isEmpty()) {
        pluginhost::PluginHost &host = pluginhost::PluginHost::instance();
        host.setSearchPath(bundles);
        render::pluginHost();
        const auto catalog = catalogPath.isEmpty() ? pluginhost::RecordedCatalog(QJsonObject())
                                                   : pluginhost::RecordedCatalog::fromFile(catalogPath);
        if (!catalogPath.isEmpty() && !catalog.isValid())
            reports.first().errors << QStringLiteral("%1: not a recorded catalogue").arg(catalogPath);
        for (Report &r : reports) {
            const QString dir = QDir(r.bundle).canonicalPath();
            const pluginhost::ModuleRecord *m = nullptr;
            for (const auto &mod : host.modules())
                if (QDir(mod->bundleDir).canonicalPath() == dir)
                    m = mod.get();
            if (!m) {
                r.errors << QStringLiteral("not loaded");
                continue;
            }
            if (!m->refusal.isEmpty()) {
                r.errors << QStringLiteral("refused: %1").arg(m->refusal);
                continue;
            }
            for (const pluginhost::ClassRecord *c : m->classes) {
                if (!c->refusal.isEmpty()) {
                    r.warnings << QStringLiteral("class %1 refused: %2").arg(c->name, c->refusal);
                    continue;
                }
                r.notes << QStringLiteral("class %1 %2 \"%3\" in %4: %5").arg(pluginhost::kindName(c->kind), c->name, c->displayName, c->folder,
                                                                             c->descriptorText());
                if (catalog.isValid()) {
                    r.errors << catalog.check(*c);
                    if (catalog.knows(*c) && !m->id.startsWith(QLatin1String("org.integra.obc.")))
                        r.warnings << QStringLiteral("class %1 has a name of the recorded catalogue (%2)").arg(c->name, c->catalogId());
                }
            }
        }
        if (!scene.isEmpty()) {
            render::AssetLibrary lib;
            lib.addPath(QFileInfo(scene).absolutePath());
            QString e;
            auto s = render::AssetLibrary::loadScene(scene, {}, &lib, &e);
            auto renderer = render::OffscreenRenderer::create(render::OffscreenRenderer::Backend::Auto, &e);
            if (!s || !renderer) {
                reports.first().errors << QStringLiteral("render: %1").arg(e);
            } else {
                render::EvalOptions eo;
                const render::EvaluatedScene ev = render::SceneEvaluator::evaluate(*s->document, &lib, eo);
                render::RenderOptions ro;
                const render::RenderResult rr = renderer->render(ev, ro);
                if (!rr.ok)
                    reports.first().errors << QStringLiteral("render: %1").arg(rr.error);
                else if (!output.isEmpty())
                    rr.image.save(output);
                for (const QString &a : ev.approximations)
                    reports.first().notes << QStringLiteral("render: approximate: %1").arg(a);
            }
        }
    }
    int errors = 0;
    if (describe) {
        // The classes of every loaded bundle as JSON; errors go to stderr.
        QJsonArray classes;
        for (const auto &mod : pluginhost::PluginHost::instance().modules())
            if (mod->refusal.isEmpty())
                for (const pluginhost::ClassRecord *c : mod->classes)
                    if (c->refusal.isEmpty())
                        classes.append(describeClass(*mod, *c));
        for (const Report &r : reports) {
            errors += int(r.errors.size());
            for (const QString &e : r.errors)
                QTextStream(stderr) << r.bundle << ": error: " << e << "\n";
        }
        out() << QJsonDocument(classes).toJson();
        return errors ? 1 : 0;
    }
    QJsonArray all;
    for (const Report &r : reports) {
        errors += int(r.errors.size());
        if (json) {
            all.append(r.json());
            continue;
        }
        out() << r.bundle << ": " << (r.errors.isEmpty() ? "ok" : "FAILED") << "\n";
        for (const QString &e : r.errors)
            out() << "  error: " << e << "\n";
        for (const QString &w : r.warnings)
            out() << "  warning: " << w << "\n";
        for (const QString &n : r.notes)
            out() << "  " << n << "\n";
    }
    if (json)
        out() << QJsonDocument(all).toJson();
    return errors ? 1 : 0;
}
