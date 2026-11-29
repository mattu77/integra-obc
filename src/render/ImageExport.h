// Image export encoders (specs/protocol/image-export.md, cited IX§n): the
// file formats of `IMAGE EXPORT` with the channel table of IX§4.1 and the
// file-name rule of IX§2.4. Pure: stored pixels in, file bytes out; no
// renderer, no hub, no file access.
#pragma once

#include "codec/AssetData.h"

#include <QByteArray>
#include <QString>

#include <optional>

namespace obc::render::imgexport {

// What a stored image holds per pixel (IX§4.1). Rgbe is the four stored bytes
// of an HDR image (IX§4.3); the 8-bit formats write them as they are, like Rgba.
enum class Kind { Gray, GrayAlpha, Rgb, Rgba, Rgbe };

struct Pixels {
    int width = 0;
    int height = 0;
    Kind kind = Kind::Rgba;
    QByteArray data; // top row first, no row padding, colour not premultiplied

    int bytesPerPixel() const;
    bool hasAlpha() const { return kind == Kind::GrayAlpha || kind == Kind::Rgba || kind == Kind::Rgbe; }
    bool isGray() const { return kind == Kind::Gray || kind == Kind::GrayAlpha; }
    bool isValid() const;
};

enum class Format { Tiff, Bmp, Sgi, Jpeg, Psd, Tga, Xpm, Hdr, Png };

// The encoder of a format token, without regard to case (IX§2.4, §6 item 6):
// tiff tif bmp sgi jpg jpeg psd tga xpm hdr png. Anything else (an empty
// token, a leading dot, a trailing space): none.
std::optional<Format> formatOf(const QString &token);

// The file the engine writes (IX§2.4): `<filename>.<format>` with the token
// exactly as sent, unless the name already ends in ".<format>" (case-blind).
QString fileName(const QString &filename, const QString &format);

// The stored picture as export pixels: RGBA, RGB and luminance pictures as
// they are (rows turned top-down); a float picture as RGBE [I]. Invalid for
// formats the codec does not know.
Pixels fromPicture(const codec::ImagePicture &picture);
// Radiance RGBE of a linear colour (the usual shared-exponent coding).
void floatToRgbe(float r, float g, float b, uchar out[4]);

// The file bytes; nullopt when the format cannot hold this image (IX§4.3:
// `hdr` for anything but four stored bytes per pixel) or the pixels are invalid.
std::optional<QByteArray> encode(const Pixels &pixels, Format format);

// XPM colours are limited to this many entries, the `None` entry included (IX§4.2).
constexpr int kXpmMaxColours = 256;
// Alpha below this value becomes `None` in an XPM [I: the original thresholds, value not recorded].
constexpr int kXpmAlphaThreshold = 128;
constexpr int kJpegQuality = 98;

} // namespace obc::render::imgexport
