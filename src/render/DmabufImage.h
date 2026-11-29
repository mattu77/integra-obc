// A Vulkan image over a dma-buf made elsewhere (a display's scan-out buffer, OO§7.6): the
// renderer draws into memory another API shows. Linux and Vulkan only; everywhere else
// the functions say no.
#pragma once

#include <QByteArray>
#include <QList>
#include <QSize>
#include <QString>
#include <QtGlobal>

class QRhi;

namespace obc::render {

// The device extensions an import needs; a QRhi made with them (and a device that has
// them) can import.
QList<QByteArray> dmabufImportDeviceExtensions();

// The DRM format modifiers the device can render to for a BGRA8 image (empty: no import).
QList<quint64> dmabufRenderModifiers(QRhi *rhi);

struct DmabufImage {
    quint64 image = 0;  // VkImage, VK_FORMAT_B8G8R8A8_UNORM, colour attachment
    quint64 memory = 0; // VkDeviceMemory
    bool valid() const { return image != 0; }
};

// Imports plane 0 of the dma-buf `fd` (not taken over: the caller keeps and closes it) as a
// single-plane image of `size` with the given modifier, row pitch and offset.
bool importDmabufImage(QRhi *rhi, int fd, QSize size, quint64 modifier, quint32 rowPitch, quint32 offset, DmabufImage *out, QString *error);
// After the QRhi objects made over it are gone and the device is idle.
void destroyDmabufImage(QRhi *rhi, DmabufImage *image);

} // namespace obc::render
