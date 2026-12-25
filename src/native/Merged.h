// Merged geometries in the live model (specs/protocol/merge-split-geometry.md,
// cited MS§n): the container tree of a merged geometry lives as containers of
// its owner (Container::inner), its directors as ordinary directors of the
// scene's stage below the owner's merged director (ContainerData::mergedDirector),
// and the channels of the inner containers name those directors by their stage
// path. The stored form (MS§6: the tree in 0581 › 07C0, the directors in
// 0581 › 0587 with relative channel paths, the stage place-holder 0431) exists
// only in saved bytes: this file converts both ways.
#pragma once

#include "Runtime.h"

#include <QSet>

namespace obc::native::merged {

// A container whose geometry slot holds a reference to an asset (S§8.1, AD§3.5).
bool isReference(const Container &k);
// A container that holds a merged geometry with its tree in the live model
// (embedded, or the tree instance of a reference; MS§2 `UNGROUP`).
bool hasTree(const Container &k);
// A Transition Logic object a Toggle loaded (`OBC_TL_OBJECT`, TL§1.6): it and its directors are not
// stored with the scene.
bool isTransient(const Container &k);

// The header of a geometry object 0581 (S§8.2) and the lists every object ends with (ES§6.6).
Element geometryHeader(const QString &name, quint32 kind);
Element withTrailer(Element e);
// <07C0 <07C0 <07C3 [0]>>>: the tree of a merged geometry in the live model (its rows are containers).
Element emptyTree();
// Releases a director's handles (events, action channels, keys) and its run state.
void releaseDirector(Runtime &rt, Scene &s, const DirectorId &id);

// Scene load (MS§6.1–6.3): moves every embedded tree into inner containers, the
// 0587 director trees into the stage (at the 0431 place-holders, in tree order)
// and makes the channel paths of the inner containers absolute.
void expandLoaded(Runtime &rt, Scene &s);

// The tree instance of a reference (MS§7.2): inner containers from the asset's
// geometry object `g0581` (reference indices already the scene's), a top-level
// merged director named `name` with the asset's directors below it. False when
// the object holds no tree.
bool instantiate(Runtime &rt, Scene &s, Container &owner, Element g0581, const QString &name);
// Removes the inner containers and the merged director of `owner` (its geometry
// slot is replaced or deleted).
void dropTree(Runtime &rt, Scene &s, Container &owner);

// Removes directors with their sub-directors from the stage (their channels are
// gone or moved already).
void removeDirectors(Runtime &rt, Scene &s, const QSet<Handle> &roots);

// The document as a save writes it (MS§6.1): assembleRoot with the embedded
// trees, their 0587, relative channel paths and the stage place-holders;
// references are written as references.
Element storedRoot(Runtime &rt, Scene &s, QList<Handle> *order);
// The geometry object 0581 of `k` as an asset stores it (MS§6.4): the same
// form with new container uuids; `position` keeps 042E / 0432 (SAVE_AS).
Element storedGeometry(Runtime &rt, Scene &s, const Container &k, bool position);

// MS§6.3: the flag word 1820 of a tree with these roots.
quint32 contentFlags(Runtime &rt, const Container &owner);

// Rewrites the 02C0 of every channel of `k` through `map` (old path → new path).
void rewriteChannelPaths(Runtime &rt, Container &k, const QHash<QString, QString> &map);

} // namespace obc::native::merged
