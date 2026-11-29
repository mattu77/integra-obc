#version 440
// The DVE's picture inside its box (LI§4.2): the picture where the content
// rectangle shows it, the border colour elsewhere; premultiplied and scaled by
// ALPHA, composited under the frame by the blend state (dst over).
layout(std140, binding = 0) uniform Dve {
    mat4 corr;
    vec4 clip;
    vec4 box;
    vec4 content;
    vec4 shown;
    vec4 border;
    vec4 params;
    vec4 pixels;
};
layout(binding = 1) uniform sampler2D tex;
layout(location = 0) in vec2 vBox;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec4 c;
    bool pre = false;
    vec2 size = box.zw * pixels.xy;
    vec2 p = vBox * size;
    float d = min(min(p.x, size.x - p.x), min(p.y, size.y - p.y));
    if (params.z > 0.5 && d <= 2.0) {
        // No signal in an editor view: an outline of the box ("Show DVE Channels"), over the
        // channel's test card when it has one (params.y), else alone.
        c = vec4(0.62, 0.62, 0.62, 1.0);
    } else if (params.z > 0.5 && params.y < 0.5) {
        discard;
    } else {
        vec2 uv = (vBox - content.xy) / max(content.zw, vec2(1e-6));
        bool inside = params.y > 0.5 && uv.x >= shown.x && uv.x <= shown.z && uv.y >= shown.y && uv.y <= shown.w;
        c = inside ? texture(tex, uv) : border;
        // An Image channel with COLOR_BLEND_MODE PREMULTIPLIED_ALPHA (params.w, IC§4.5): the
        // picture's colour is taken as already multiplied by its alpha.
        pre = inside && params.w > 0.5;
    }
    fragColor = (pre ? c : vec4(c.rgb * c.a, c.a)) * params.x;
}
