// QImage <-> image asset picture (asset-data.md §2.2). Separate from the core
// codec so that obccodec itself only needs Qt Core and zlib.
#pragma once

#include "AssetData.h"

#include <QImage>

namespace obc::codec {

// Top-down QImage (RGBA8888, RGB888 or Grayscale8 by the GL format; alpha and
// luminance-alpha pictures as RGBA8888 (1, 1, 1, A) / (L, L, L, A), RT§2.5.1).
QImage pictureToImage(const ImagePicture &picture);
// The stored GL format of a picture made by pictureToImage that the texture environment
// treats apart (GlAlpha, GlLuminance, GlLuminanceAlpha; kept as the image's text "obc.gl",
// which a format conversion keeps), 0 for every other image.
quint32 textureFormat(const QImage &image);
// Bottom-up picture; alpha images become RGBA, opaque ones RGB, grayscale luminance.
ImagePicture imageToPicture(const QImage &image);

} // namespace obc::codec
