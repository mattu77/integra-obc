#version 440
// A Live channel as DVE (live-inputs.md LI§4.2): the crop rectangle of the box,
// in output fractions (top-left origin, y down); vBox is the position in box fractions.
layout(std140, binding = 0) uniform Dve {
    mat4 corr;
    vec4 clip;    // x0 y0 x1 y1
    vec4 box;     // x0 y0 w h
    vec4 content; // the picture's rectangle in box fractions: x0 y0 w h
    vec4 shown;   // its shown part (CONTENT*CROP): u0 v0 u1 v1
    vec4 border;  // straight rgba
    vec4 params;  // alpha, has signal, placeholder outline, -
    vec4 pixels;  // output width, height
};
layout(location = 0) out vec2 vBox;
void main()
{
    const vec2 c[4] = vec2[4](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));
    vec2 t = c[gl_VertexIndex];
    vec2 p = mix(clip.xy, clip.zw, t);
    vBox = (p - box.xy) / max(box.zw, vec2(1e-6));
    gl_Position = corr * vec4(2.0 * p.x - 1.0, 1.0 - 2.0 * p.y, 0.0, 1.0);
}
