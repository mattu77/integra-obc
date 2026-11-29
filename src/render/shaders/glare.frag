#version 440
// Light glares (v4/postfx-v4.md R4P§5) [V directions / positions from
// pfx2d_glare*, I filter]: at half resolution, every streak gathers SAMPLES
// taps of the thresholded frame along its direction; the tap at t ∈ [0, 1)
// lies LENGTH · (Start + t) away (frame units) and takes the spectral colour
// and the weight of its third of the streak (SPREAD mixes towards the colour;
// each third's taps gather at its middle by the fill fraction).

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Glare {
    vec4 size;      // xy this target's (and the source's) size, z the filled fraction of each colour's third
    vec4 params;    // x taps, y streaks, w INTENSITY
    vec4 params2;   // x start, y length (frame units), z swirl (radians over the streak), w colour separation 0…1
    vec4 axes;      // xy uv per frame unit along x / y (the y sign of the framebuffer included)
    vec4 angles[4]; // the streak angles (radians), four per vec4
    vec4 colours[3]; // rgb the spectral colour, a the third's weight (the sum over its taps)
} u;

layout(binding = 1) uniform sampler2D src;

void main()
{
    vec2 uv = gl_FragCoord.xy / u.size.xy;
    int taps = int(u.params.x);
    int streaks = int(u.params.y);
    vec3 mean = (u.colours[0].rgb + u.colours[1].rgb + u.colours[2].rgb) / 3.0;
    vec3 sum = vec3(0.0);
    for (int s = 0; s < streaks; ++s) {
        float a0 = u.angles[s / 4][s % 4];
        for (int j = 0; j < taps; ++j) {
            float t = (float(j) + 0.5) / float(taps);
            int k = min(int(t * 3.0), 2);
            t = (float(k) + 0.5 + (t * 3.0 - float(k) - 0.5) * u.size.z) / 3.0;
            float a = a0 + u.params2.z * t;
            float d = u.params2.y * (u.params2.x + t);
            vec2 off = vec2(cos(a), sin(a)) * u.axes.xy * d;
            vec3 col = mix(mean, u.colours[k].rgb, u.params2.w);
            sum += col * (u.colours[k].a * texture(src, uv - off).rgb);
        }
    }
    fragColor = vec4(sum * (3.0 * u.params.w / float(max(taps, 1))), 1.0);
}
