// Writer of Autodesk FBX files, binary and ASCII, from a generic node tree (codec/FbxFile.h).
// Written from the publicly documented file layout, like the reader; no third-party code.
// What the tree holds is the caller's business (native/FbxExport.h builds an FBX 7.4 scene;
// specs/protocol/obc-export.md, cited OX§n).
//
// Binary (OX§5.1): the 27-byte header, node records with 32-bit offsets (64-bit from version
// 7500), arrays stored uncompressed, the null record after every nested list, and the footer
// (footer id, alignment padding to 16 bytes, version, 120 zero bytes, the closing magic).
// ASCII (OX§5.2): `Name: values {`, object names as "Class::Name", arrays as `*N { a: … }`,
// raw data as base64 text, key attribute data as the floats' bit patterns.
#pragma once

#include "FbxFile.h"

#include <QByteArray>
#include <QList>

#include <initializer_list>

namespace obc::codec::fbx {

// Values with their binary type code.
Value vInt(qint32 v);                       // I
Value vLong(qint64 v);                      // L (object ids, times)
Value vBool(bool v);                        // C
Value vDouble(double v);                    // D
Value vFloat(float v);                      // F
Value vString(const QByteArray &s);         // S
Value vString(const char *s);
Value vString(const QString &s);            // UTF-8
// An object name: "<name>\0\1<class>" (ASCII: "Class::Name").
Value vName(const QByteArray &cls, const QString &name);
Value vRaw(const QByteArray &bytes);        // R
Value vInts(const QList<qint64> &v);        // i
Value vLongs(const QList<qint64> &v);       // l
Value vDoubles(const QList<double> &v);     // d
Value vFloats(const QList<double> &v);      // f

Node node(const QByteArray &name, std::initializer_list<Value> props = {}, std::initializer_list<Node> children = {});
Node node(const QByteArray &name, const QList<Value> &props, const QList<Node> &children = {});
// A node with a nested list even when it has no children (an object record, `Properties70`).
Node block(const QByteArray &name, const QList<Value> &props, const QList<Node> &children = {});

// `doc.version` (0: 7400) goes into the header and the footer.
QByteArray writeBinary(const Document &doc);
QByteArray writeAscii(const Document &doc);
// By `doc.ascii`.
QByteArray write(const Document &doc);

} // namespace obc::codec::fbx
