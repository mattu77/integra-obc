// Feeds for the native view without the interpreter (tests, the benchmark,
// fidelity runs): a SceneSource from a decoded scene document, the director
// clocks of a stage time, and the View delta of a probe frame. The editor's
// feeds come from the native backend's publisher instead.
#pragma once

#include "native/ViewFeed.h"

#include <memory>

namespace obc::codec {
class SceneDocument;
} // namespace obc::codec

namespace obc::render {
class AssetLibrary;
} // namespace obc::render

namespace obc::nativeview {

// The document's element tree as a source: containers numbered in pre-order
// from `firstContainerHandle`; the referenced items that `assets` knows are
// included (images, geometry).
std::shared_ptr<const native::SceneSource> sourceFromDocument(const codec::SceneDocument &doc, qint64 sceneHandle,
                                                              qint64 firstContainerHandle, render::AssetLibrary *assets);
// Index paths of the directors (S§12.3 02C0: "0", "0/1", …) in document order.
QStringList directorPaths(const codec::SceneDocument &doc);
// Stopped clocks showing the stage time `stageTime` (each director at its
// own time: the stage time minus the offsets of it and its ancestors, RA§1).
QList<native::DirectorClock> clocksAt(const codec::SceneDocument &doc, double stageTime);
// Running clocks from stage time 0 at `startNs`, every director looping
// through its `period` (benchmarks: playback of every director, NF§5.2 P2).
QList<native::DirectorClock> runningClocks(const codec::SceneDocument &doc, qint64 startNs, double fieldRate = 50);

} // namespace obc::nativeview
