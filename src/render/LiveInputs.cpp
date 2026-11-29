#include "LiveInputs.h"

#include <QFont>
#include <QLinearGradient>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>

#include <array>
#include <atomic>

namespace obc::render::live {

namespace {

struct Slot {
    QImage image;
    quint64 serial = 0;
    QSize size{1920, 1080};
    bool configured = false;
    bool alpha = false;
};

struct Registry {
    QMutex mutex;
    std::array<Slot, Channels> channelSlots;
    std::atomic<quint64> generation{0};
    std::atomic<int> mode{int(InactiveMode::TestCard)};
    QMutex hookMutex;
    std::shared_ptr<StageClipHandler> stage;
    std::shared_ptr<ProgramTickHandler> tick;
};

Registry &reg()
{
    static Registry r;
    return r;
}

bool valid(int channel)
{
    return channel >= 1 && channel <= Channels;
}

} // namespace

InactiveMode inactiveMode()
{
    return InactiveMode(reg().mode.load());
}

void setInactiveMode(InactiveMode mode)
{
    if (reg().mode.exchange(int(mode)) != int(mode))
        ++reg().generation;
}

void publish(int channel, const QImage &rgba)
{
    if (!valid(channel) || rgba.isNull())
        return;
    Registry &r = reg();
    {
        QMutexLocker lock(&r.mutex);
        Slot &s = r.channelSlots[size_t(channel - 1)];
        s.image = rgba;
        s.size = rgba.size();
        ++s.serial;
    }
    ++r.generation;
}

void clear(int channel)
{
    if (!valid(channel))
        return;
    Registry &r = reg();
    {
        QMutexLocker lock(&r.mutex);
        Slot &s = r.channelSlots[size_t(channel - 1)];
        if (s.image.isNull())
            return;
        s.image = QImage();
        ++s.serial;
    }
    ++r.generation;
}

void setResolution(int channel, QSize size)
{
    if (!valid(channel) || size.isEmpty())
        return;
    QMutexLocker lock(&reg().mutex);
    reg().channelSlots[size_t(channel - 1)].size = size;
}

void setConfigured(int channel, bool configured)
{
    if (!valid(channel))
        return;
    QMutexLocker lock(&reg().mutex);
    reg().channelSlots[size_t(channel - 1)].configured = configured;
}

bool isConfigured(int channel)
{
    if (!valid(channel))
        return false;
    QMutexLocker lock(&reg().mutex);
    return reg().channelSlots[size_t(channel - 1)].configured;
}

void setHasAlpha(int channel, bool alpha)
{
    if (!valid(channel))
        return;
    QMutexLocker lock(&reg().mutex);
    reg().channelSlots[size_t(channel - 1)].alpha = alpha;
}

bool hasAlpha(int channel)
{
    if (!valid(channel))
        return false;
    if (channel > GfxBase)
        return true; // a GFX picture carries the nested scene's key (GFX§6)
    QMutexLocker lock(&reg().mutex);
    return reg().channelSlots[size_t(channel - 1)].alpha;
}

Frame frame(int channel)
{
    if (!valid(channel))
        return {};
    QMutexLocker lock(&reg().mutex);
    const Slot &s = reg().channelSlots[size_t(channel - 1)];
    return {s.image, s.serial};
}

QSize resolution(int channel)
{
    if (!valid(channel))
        return {1920, 1080};
    QMutexLocker lock(&reg().mutex);
    return reg().channelSlots[size_t(channel - 1)].size;
}

bool hasSignal(int channel)
{
    if (!valid(channel))
        return false;
    QMutexLocker lock(&reg().mutex);
    return !reg().channelSlots[size_t(channel - 1)].image.isNull();
}

quint64 generation()
{
    return reg().generation.load();
}

QImage noSignalImage()
{
    static const QImage black = [] {
        QImage i(1, 1, QImage::Format_RGBA8888);
        i.fill(QColor(0, 0, 0, 255));
        return i;
    }();
    static const QImage transparent = [] {
        QImage i(1, 1, QImage::Format_RGBA8888);
        i.fill(QColor(0, 0, 0, 0));
        return i;
    }();
    return inactiveMode() == InactiveMode::Transparent ? transparent : black;
}

QImage transparentImage()
{
    static const QImage t = [] {
        QImage i(1, 1, QImage::Format_RGBA8888);
        i.fill(QColor(0, 0, 0, 0));
        return i;
    }();
    return t;
}

QString placeholderLabel(int picture)
{
    if (picture > ImageBase)
        return QStringLiteral("Image %1").arg(picture - ImageBase);
    if (picture > GfxBase)
        return QStringLiteral("GFX %1").arg(picture - GfxBase);
    if (picture > LiveChannels)
        return QStringLiteral("Clip %1").arg(picture - LiveChannels);
    return QStringLiteral("Live %1").arg(picture);
}

namespace {

QImage makeTestCard(const QString &label)
{
    constexpr int W = 960, H = 540;
    QImage img(W, H, QImage::Format_RGBA8888);
    img.fill(QColor(58, 58, 62));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    // The grid: 16 × 9 squares of 60 px, white lines.
    p.setPen(QPen(QColor(225, 225, 225), 2));
    for (int x = 0; x <= W; x += 60)
        p.drawLine(QPointF(x, 0), QPointF(x, H));
    for (int y = 0; y <= H; y += 60)
        p.drawLine(QPointF(0, y), QPointF(W, y));
    // The circle: colour bars on top, a grey ramp below, a cross in the middle.
    const QPointF c(W / 2.0, H / 2.0);
    const double r = 240;
    QPainterPath circle;
    circle.addEllipse(c, r, r);
    p.save();
    p.setClipPath(circle);
    p.fillRect(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r), QColor(16, 16, 16));
    static const QColor bars[] = {QColor(235, 235, 235), QColor(235, 235, 16), QColor(16, 235, 235), QColor(16, 235, 16),
                                  QColor(235, 16, 235), QColor(235, 16, 16), QColor(16, 16, 235), QColor(16, 16, 16)};
    const double bw = 2 * r / 8;
    for (int i = 0; i < 8; ++i)
        p.fillRect(QRectF(c.x() - r + i * bw, c.y() - r, bw + 0.5, r * 0.9), bars[i]);
    QLinearGradient ramp(QPointF(c.x() - r, 0), QPointF(c.x() + r, 0));
    ramp.setColorAt(0, QColor(0, 0, 0));
    ramp.setColorAt(1, QColor(255, 255, 255));
    p.fillRect(QRectF(c.x() - r, c.y() + r * 0.45, 2 * r, r * 0.3), ramp);
    // The name band across the middle.
    p.fillRect(QRectF(c.x() - r, c.y() - r * 0.1, 2 * r, r * 0.55), QColor(16, 16, 16));
    p.restore();
    p.setPen(QPen(QColor(240, 240, 240), 3));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(c, r, r);
    p.setPen(QPen(QColor(240, 240, 240), 2));
    p.drawLine(QPointF(c.x() - 18, c.y() + r * 0.85), QPointF(c.x() + 18, c.y() + r * 0.85));
    p.drawLine(QPointF(c.x(), c.y() + r * 0.85 - 18), QPointF(c.x(), c.y() + r * 0.85 + 18));
    QFont f;
    f.setFamilies({QStringLiteral("DejaVu Sans"), QStringLiteral("Liberation Sans"), QStringLiteral("Arial"), QStringLiteral("Sans Serif")});
    f.setPixelSize(64);
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(245, 245, 245));
    p.drawText(QRectF(c.x() - r, c.y() - r * 0.1, 2 * r, r * 0.55), Qt::AlignCenter, label);
    p.end();
    return img;
}

} // namespace

QImage placeholderImage(int picture)
{
    if (inactiveMode() != InactiveMode::TestCard)
        return noSignalImage(); // black or transparent
    static QMutex mutex;
    static std::array<QImage, Pictures + 1> cards;
    if (picture < 1 || picture > Pictures)
        return noSignalImage();
    QMutexLocker lock(&mutex);
    QImage &card = cards[size_t(picture)];
    if (card.isNull())
        card = makeTestCard(placeholderLabel(picture));
    return card;
}

QImage blackImage()
{
    static const QImage black = [] {
        QImage i(1, 1, QImage::Format_RGBA8888);
        i.fill(QColor(0, 0, 0, 255));
        return i;
    }();
    return black;
}

void setStageClipHandler(StageClipHandler handler)
{
    QMutexLocker lock(&reg().hookMutex);
    reg().stage = handler ? std::make_shared<StageClipHandler>(std::move(handler)) : nullptr;
}

void stageClip(int clipChannel, const StageClipDemand &demand)
{
    std::shared_ptr<StageClipHandler> h;
    {
        QMutexLocker lock(&reg().hookMutex);
        h = reg().stage;
    }
    if (h)
        (*h)(clipChannel, demand);
}

void setProgramTickHandler(ProgramTickHandler handler)
{
    QMutexLocker lock(&reg().hookMutex);
    reg().tick = handler ? std::make_shared<ProgramTickHandler>(std::move(handler)) : nullptr;
}

void programTick(qint64 tick, qint64 tickNs, double rate)
{
    std::shared_ptr<ProgramTickHandler> h;
    {
        QMutexLocker lock(&reg().hookMutex);
        h = reg().tick;
    }
    if (h)
        (*h)(tick, tickNs, rate);
}

} // namespace obc::render::live
