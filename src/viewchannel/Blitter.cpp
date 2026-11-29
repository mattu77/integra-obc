#include "Blitter.h"

#include <QFile>
#include <rhi/qrhi.h>

namespace obc::viewchannel {

namespace {

QShader loadShader(const char *name)
{
    QFile f(QStringLiteral(":/obcviewchannel/shaders/%1.qsb").arg(QLatin1String(name)));
    return f.open(QIODevice::ReadOnly) ? QShader::fromSerialized(f.readAll()) : QShader();
}

struct Uniforms {
    float uvRect[4];
    float flags[4];
};

} // namespace

Blitter::Blitter(QRhi *rhi) : m_rhi(rhi) {}

Blitter::~Blitter()
{
    delete m_ps;
    qDeleteAll(m_srbs);
    delete m_nearest;
    delete m_linear;
    delete m_ubuf;
}

bool Blitter::ensure(QRhiRenderPassDescriptor *rp, QRhiTexture *texture, bool linear)
{
    if (!m_ubuf) {
        m_ubuf = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms));
        m_ubuf->create();
        m_nearest = m_rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                      QRhiSampler::ClampToEdge);
        m_nearest->create();
        m_linear = m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None, QRhiSampler::ClampToEdge,
                                     QRhiSampler::ClampToEdge);
        m_linear->create();
    }
    QRhiShaderResourceBindings *&srb = m_srbs[qMakePair(texture, linear)];
    if (!srb) {
        srb = m_rhi->newShaderResourceBindings();
        srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, m_ubuf),
                          QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, texture,
                                                                    linear ? m_linear : m_nearest)});
        if (!srb->create()) {
            delete srb;
            m_srbs.remove(qMakePair(texture, linear));
            return false;
        }
    }
    m_srb = srb;
    if (!m_ps || m_rp != rp) {
        delete m_ps;
        m_ps = m_rhi->newGraphicsPipeline();
        m_ps->setTopology(QRhiGraphicsPipeline::TriangleStrip);
        m_ps->setShaderStages({{QRhiShaderStage::Vertex, loadShader("blit.vert")}, {QRhiShaderStage::Fragment, loadShader("blit.frag")}});
        m_ps->setVertexInputLayout({});
        m_ps->setShaderResourceBindings(m_srb);
        m_ps->setRenderPassDescriptor(rp);
        if (!m_ps->create()) {
            delete m_ps;
            m_ps = nullptr;
            return false;
        }
        m_rp = rp;
    }
    return true;
}

bool Blitter::prepare(QRhiResourceUpdateBatch *updates, QRhiRenderPassDescriptor *rp, QRhiTexture *texture, QRectF uv, bool linear, int signal, bool unshaped)
{
    if (!texture || !ensure(rp, texture, linear))
        return false;
    Uniforms u{{float(uv.left()), float(uv.top()), float(uv.right()), float(uv.bottom())}, {m_rhi->isYUpInNDC() ? 1.f : 0.f, float(signal), unshaped ? 1.f : 0.f, 0}};
    updates->updateDynamicBuffer(m_ubuf, 0, sizeof(u), &u);
    return true;
}

void Blitter::forget(QRhiTexture *texture)
{
    for (bool linear : {false, true})
        if (QRhiShaderResourceBindings *srb = m_srbs.take(qMakePair(texture, linear))) {
            if (srb == m_srb)
                m_srb = nullptr;
            srb->deleteLater();
        }
}

void Blitter::draw(QRhiCommandBuffer *cb, QSize px)
{
    if (!m_ps || !m_srb)
        return;
    cb->setGraphicsPipeline(m_ps);
    cb->setViewport(QRhiViewport(0, 0, float(px.width()), float(px.height())));
    cb->setShaderResources(m_srb);
    cb->draw(4);
}

} // namespace obc::viewchannel
