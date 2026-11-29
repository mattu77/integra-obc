// The objects a new scene and new properties are made from (persistence.md
// NP§4): engine saves of a fresh V4 / V3 scene and of the parts scenes,
// shipped as resources; never synthesized field by field (NR§1 rule 2).
// Without OBC_ENGINE_DATA those resources are not compiled in and the same
// objects are OBC's own, built in memory by OwnTemplates.cpp.
#pragma once

#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"

#include <QHash>
#include <QString>

#include <optional>

namespace obc::native {

class Templates
{
public:
    Templates();
    // The fresh-scene item (units as the engine saved them, NP§4.1, §4.2).
    const codec::AssetItem &scene(bool v4) const { return v4 ? m_v4 : m_v3; }
    bool isValid() const { return m_valid; }
    QString error() const { return m_error; }
    // A parts scene by name ("parts_v4", "parts_v3", "parts_v3b"; "parts_ext": a
    // Noggi with an EXTRUSION, the engine's save of the VizScript live check).
    const codec::AssetItem *parts(const QString &name) const;
    // The 0300 element of a parts container ("rect" of parts_v4).
    const codec::Element *partsContainer(const QString &parts, const QString &container) const;
    // The stream root of a parts scene (directors, events, scene-level objects).
    const codec::Element *partsRoot(const QString &parts) const;
    // An engine-made image asset (NP§6: the unit layout of an image import).
    const codec::AssetItem &image() const { return m_image; }
    // An engine-made material asset (47, AD§1/§4: IconSmall, Icon, IconLarge,
    // Data, VERSION): the unit layout of material asset saves.
    const codec::AssetItem &material() const { return m_material; }

private:
    bool load(const QString &resource, codec::AssetItem *out);
    codec::AssetItem m_v4, m_v3, m_image, m_material;
    QHash<QString, codec::AssetItem> m_parts;
    QHash<QString, codec::Element> m_partsDocs; // stream roots of the parts scenes
    mutable QHash<QString, const codec::Element *> m_containerCache; // partsContainer() lookups
    bool m_valid = false;
    QString m_error;
};

} // namespace obc::native
