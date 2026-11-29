// OBC Plugin SDK: GLSL helpers for plugin shaders (SKA§10.3). Write shaders in
// Vulkan-flavoured GLSL 440; these keep one source correct on Vulkan, OpenGL,
// Metal and Direct3D.
#ifndef OBC_GPU_GLSL
#define OBC_GPU_GLSL

// The host's clip correction (QRhi::clipSpaceCorrMatrix), passed in a plugin's
// own uniform block as `mat4 obc_clip_correction`.
vec4 obc_clip(mat4 clipCorrection, vec4 pos)
{
    return clipCorrection * pos;
}

// A render-target texture coordinate for backends whose framebuffer origin is
// at the top (y_up_framebuffer = 0 in OBCGpuInfo).
vec2 obc_uv_flip(vec2 uv, bool yUpFramebuffer)
{
    return yUpFramebuffer ? uv : vec2(uv.x, 1.0 - uv.y);
}

#endif
