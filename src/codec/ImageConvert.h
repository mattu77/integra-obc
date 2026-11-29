// QImage <-> image asset picture (asset-data.md §2.2). Separate from the core
// codec so that obccodec itself only needs Qt Core and zlib.
#pragma once

#include "AssetData.h"

#include <QImage>

namespace obc::codec {

// Top-down QImage (RGBA8888, RGB888 or Grayscale8 by the GL format).
QImage pictureToImage(const ImagePicture &picture);
// Bottom-up picture; alpha images become RGBA, opaque ones RGB, grayscale luminance.
ImagePicture imageToPicture(const QImage &image);

} // namespace obc::codec
