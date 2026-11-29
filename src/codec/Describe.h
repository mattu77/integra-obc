// JSON descriptions of parsed containers in the layout of the test vectors
// (specs/format/vectors/vdb/*.json and vectors/via/*.json); used by
// `obccodec dump` and by the tests.
#pragma once

#include "VdbFile.h"
#include "ViaArchive.h"

#include <QJsonObject>

namespace obc::codec {

// `source` is the file's bytes (for sha256 and sizes); may be empty.
QJsonObject describeVdb(const VdbFile &vdb, QByteArrayView source = {});
QJsonObject describeVia(const ViaArchive &archive, QByteArrayView source = {});

QString hexU32(quint32 v, int width = 8); // "0x68db5fb3"
QString spacedHex(QByteArrayView b);      // "01 00 01 03"

} // namespace obc::codec
