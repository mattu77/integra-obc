// Parse + round-trip checks of one asset file, as the acceptance tests of
// specs/format/README.md describe them. Used by `obccodec verify` and by the
// opt-in corpus test.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace obc::codec {

struct VerifyOptions {
    bool sceneModel = true;  // decode scenes and check decode -> encode
    bool assetModel = true;  // decode images, materials, meshes
};

struct VerifyReport {
    enum Kind { Vdb, Via, NotAsset, Failed };
    QString path;
    Kind kind = Failed;
    QString error; // parse failure of the container
    qint64 bytes = 0;

    int items = 0;
    // Units (all items): framed units, of which unframe / tokenize / round-trip ok.
    int units = 0, emptyUnits = 0, framedUnits = 0, unframeOk = 0, tokenizeOk = 0, roundTripOk = 0;
    int legacyUnits = 0; // units with unterminated / foreign-closed elements
    int versionUnits = 0, versionOk = 0;
    // Container round trip.
    bool standardLayout = true;      // vdb: fragments contiguous (V§2)
    bool containerRoundTrip = false; // vdb: reassembly per V§9; via: rebuild from records (AR§9.1)
    bool layoutRoundTrip = false;    // vdb: reassembly with the original layout
    qint64 firstDifference = -1;     // offset of the first differing byte of the container round trip
    // Checksums.
    bool headerChecksumOk = false;   // via (AR§3.3)
    int checksumItems = 0, checksumMatch = 0, checksumMismatchRefs = 0, checksumMismatchNoRefs = 0;
    // Models.
    int scenes = 0, scenesDecoded = 0, scenesRoundTrip = 0, containers = 0;
    int images = 0, imagesDecoded = 0;
    QList<quint32> otherImageFormats; // GL formats outside asset-data.md §2.2 (pixels kept, not converted)
    int materials = 0, materialsDecoded = 0;
    int geometries = 0, meshesDecoded = 0;
    QStringList problems;

    bool allOk() const;
};

VerifyReport verifyFile(const QString &path, const VerifyOptions &options = {});

} // namespace obc::codec
