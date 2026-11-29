// The program monitor's picture (specs/native/split/view-transport.md SV§6.2 SURFACE_MODE):
// the blit of the program frame as fill, key, both beside / above each other, the fill
// shaped or unshaped.
#include "viewchannel/Blitter.h"
#include "viewchannel/ViewProtocol.h"

#include <QImage>
#include <QOffscreenSurface>
#include <QTest>
#include <rhi/qrhi.h>

#include <memory>

using namespace obc;

class TstMonitorBlit : public QObject
{
    Q_OBJECT
    std::unique_ptr<QOffscreenSurface> m_surface;
    std::unique_ptr<QRhi> m_rhi;
    QImage m_frame;

    // The frame drawn into a target of `size`.
    QImage blit(QSize size, int signal, bool unshaped)
    {
        std::unique_ptr<QRhiTexture> src(m_rhi->newTexture(QRhiTexture::RGBA8, m_frame.size()));
        std::unique_ptr<QRhiTexture> dst(m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        if (!src->create() || !dst->create())
            return {};
        std::unique_ptr<QRhiTextureRenderTarget> rt(m_rhi->newTextureRenderTarget({dst.get()}));
        std::unique_ptr<QRhiRenderPassDescriptor> rp(rt->newCompatibleRenderPassDescriptor());
        rt->setRenderPassDescriptor(rp.get());
        if (!rt->create())
            return {};
        viewchannel::Blitter blitter(m_rhi.get());
        QRhiCommandBuffer *cb = nullptr;
        if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
            return {};
        QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
        u->uploadTexture(src.get(), m_frame);
        const bool ok = blitter.prepare(u, rp.get(), src.get(), QRectF(0, 0, 1, 1), false, signal, unshaped);
        cb->beginPass(rt.get(), Qt::black, {1.0f, 0}, u);
        if (ok)
            blitter.draw(cb, size);
        cb->endPass();
        QRhiReadbackResult rb;
        u = m_rhi->nextResourceUpdateBatch();
        u->readBackTexture(QRhiReadbackDescription(dst.get()), &rb);
        cb->resourceUpdate(u);
        m_rhi->endOffscreenFrame();
        if (!ok || rb.data.isEmpty())
            return {};
        QImage img(reinterpret_cast<const uchar *>(rb.data.constData()), rb.pixelSize.width(), rb.pixelSize.height(), QImage::Format_RGBA8888);
        img = img.copy();
        return m_rhi->isYUpInFramebuffer() ? img.mirrored() : img;
    }
    static QRgb px(const QImage &i, int x, int y) { return i.pixel(x, y); }
    static bool near(QRgb a, int r, int g, int b)
    {
        return qAbs(qRed(a) - r) <= 1 && qAbs(qGreen(a) - g) <= 1 && qAbs(qBlue(a) - b) <= 1 && qAlpha(a) == 255;
    }

private slots:
    void initTestCase()
    {
        QRhiGles2InitParams params;
        QSurfaceFormat core = QSurfaceFormat::defaultFormat();
        core.setVersion(4, 1);
        core.setProfile(QSurfaceFormat::CoreProfile);
        params.format = core;
        m_surface.reset(QRhiGles2InitParams::newFallbackSurface(core));
        params.fallbackSurface = m_surface.get();
        m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &params));
        if (!m_rhi)
            QSKIP("no OpenGL");
        // 2 x 2, premultiplied: opaque red | half-transparent green (64 of 128)
        //                       transparent  | quarter blue (32 of 64)
        m_frame = QImage(2, 2, QImage::Format_RGBA8888);
        auto set = [this](int x, int y, int r, int g, int b, int a) {
            uchar *p = m_frame.scanLine(y) + x * 4;
            p[0] = uchar(r), p[1] = uchar(g), p[2] = uchar(b), p[3] = uchar(a);
        };
        set(0, 0, 255, 0, 0, 255);
        set(1, 0, 0, 64, 0, 128);
        set(0, 1, 0, 0, 0, 0);
        set(1, 1, 0, 0, 32, 64);
    }
    void cleanupTestCase()
    {
        m_rhi.reset();
        m_surface.reset();
    }

    void fill()
    {
        const QImage shaped = blit(QSize(2, 2), viewchannel::MonitorFill, false);
        QVERIFY(!shaped.isNull());
        QVERIFY(near(px(shaped, 0, 0), 255, 0, 0));
        QVERIFY(near(px(shaped, 1, 0), 0, 64, 0));
        QVERIFY(near(px(shaped, 0, 1), 0, 0, 0));
        QVERIFY(near(px(shaped, 1, 1), 0, 0, 32));
        const QImage unshaped = blit(QSize(2, 2), viewchannel::MonitorFill, true);
        QVERIFY(near(px(unshaped, 0, 0), 255, 0, 0));
        QVERIFY(near(px(unshaped, 1, 0), 0, 128, 0)); // 64 · 255 / 128
        QVERIFY(near(px(unshaped, 0, 1), 0, 0, 0));   // no key: black
        QVERIFY(near(px(unshaped, 1, 1), 0, 0, 128)); // 32 · 255 / 64
    }
    void key()
    {
        for (bool unshaped : {false, true}) {
            const QImage k = blit(QSize(2, 2), viewchannel::MonitorKey, unshaped);
            QVERIFY(near(px(k, 0, 0), 255, 255, 255));
            QVERIFY(near(px(k, 1, 0), 128, 128, 128));
            QVERIFY(near(px(k, 0, 1), 0, 0, 0));
            QVERIFY(near(px(k, 1, 1), 64, 64, 64));
        }
    }
    void fillAndKey()
    {
        const QImage beside = blit(QSize(4, 2), viewchannel::MonitorFillKeyBeside, true);
        QVERIFY(!beside.isNull());
        QVERIFY(near(px(beside, 0, 0), 255, 0, 0));
        QVERIFY(near(px(beside, 1, 0), 0, 128, 0));
        QVERIFY(near(px(beside, 1, 1), 0, 0, 128));
        QVERIFY(near(px(beside, 2, 0), 255, 255, 255));
        QVERIFY(near(px(beside, 3, 0), 128, 128, 128));
        QVERIFY(near(px(beside, 2, 1), 0, 0, 0));
        QVERIFY(near(px(beside, 3, 1), 64, 64, 64));
        const QImage stacked = blit(QSize(2, 4), viewchannel::MonitorFillKeyStacked, false);
        QVERIFY(near(px(stacked, 0, 0), 255, 0, 0));
        QVERIFY(near(px(stacked, 1, 0), 0, 64, 0));
        QVERIFY(near(px(stacked, 1, 1), 0, 0, 32));
        QVERIFY(near(px(stacked, 0, 2), 255, 255, 255));
        QVERIFY(near(px(stacked, 1, 2), 128, 128, 128));
        QVERIFY(near(px(stacked, 0, 3), 0, 0, 0));
        QVERIFY(near(px(stacked, 1, 3), 64, 64, 64));
    }
};

QTEST_MAIN(TstMonitorBlit)
#include "tst_monitor_blit.moc"
