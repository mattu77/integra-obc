#include "SceneSources.h"

#include "codec/SceneData.h"
#include "render/AssetLibrary.h"
#include "render/SceneEvaluator.h"

namespace obc::nativeview {

std::shared_ptr<const native::SceneSource> sourceFromDocument(const codec::SceneDocument &doc, qint64 sceneHandle,
                                                              qint64 firstContainerHandle, render::AssetLibrary *assets)
{
    auto s = std::make_shared<native::SceneSource>();
    s->scene = sceneHandle;
    s->revision = 1;
    s->v4 = doc.globals.renderEngine.present() && doc.globals.renderEngine.value >= 4;
    s->root = std::make_shared<const codec::Element>(doc.root());
    s->references = doc.references;
    s->vizVersion = doc.vizVersion;
    const int n = int(const_cast<codec::SceneDocument &>(doc).allContainers().size());
    for (int i = 0; i < n; ++i)
        s->containerHandles.append(firstContainerHandle + i);
    if (assets)
        for (const codec::AssetId &id : doc.references)
            if (auto item = assets->item(id))
                s->assets.append(*item);
    return s;
}

QStringList directorPaths(const codec::SceneDocument &doc)
{
    QStringList out;
    QList<int> nextChild{0}; // per open depth: the index the next child gets
    QStringList stack{QString()};
    for (const codec::SceneDirector &d : doc.directors) {
        if (d.depth == 0) {
            out << QString();
            continue;
        }
        while (stack.size() > d.depth) {
            stack.removeLast();
            nextChild.removeLast();
        }
        const int index = nextChild.last()++;
        const QString path = stack.last().isEmpty() ? QString::number(index) : stack.last() + u'/' + QString::number(index);
        out << path;
        stack << path;
        nextChild << 0;
    }
    return out;
}

QList<native::DirectorClock> clocksAt(const codec::SceneDocument &doc, double stageTime)
{
    QList<native::DirectorClock> out;
    const QStringList paths = directorPaths(doc);
    for (qsizetype i = 0; i < paths.size(); ++i) {
        if (paths[i].isEmpty())
            continue;
        native::DirectorClock c;
        c.path = paths[i];
        c.handle = i;
        c.baseTime = render::SceneEvaluator::directorTime(doc, paths[i], stageTime);
        out << c;
    }
    return out;
}

QList<native::DirectorClock> runningClocks(const codec::SceneDocument &doc, qint64 startNs, double fieldRate)
{
    QList<native::DirectorClock> out = clocksAt(doc, 0);
    for (native::DirectorClock &c : out) {
        c.baseNs = startNs;
        c.direction = 1;
        c.fieldRate = fieldRate;
    }
    return out;
}

} // namespace obc::nativeview
