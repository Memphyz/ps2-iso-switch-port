#version 450

// The loading screen (switch/src/host/nx_loading.cpp), drawn whole here:
// a grid floor running toward the viewer, a ring of spectrum bars around
// two turning arcs and a beating core, "CARREGANDO" in LED dots and a
// progress bar with its percentage. No textures.
//
// Coordinates: p is in screen heights from the centre, y up.

layout(location = 0) out vec4 outColor;

layout(std140, binding = 0) uniform Loading
{
    vec4 params; // seconds since boot, progress 0..1, opacity, intro 0..1
    vec4 screen; // width, height in pixels
};

const float kTau = 6.28318530718;

// 5x7 glyphs, a row each, bit 4 the leftmost dot: 0-9, C A R E G N D O, %.
const int kGlyphs[133] = int[](
    14, 17, 19, 21, 25, 17, 14,  // 0
    4, 12, 4, 4, 4, 4, 14,       // 1
    14, 17, 1, 2, 4, 8, 31,      // 2
    31, 2, 4, 2, 1, 17, 14,      // 3
    2, 6, 10, 18, 31, 2, 2,      // 4
    31, 16, 30, 1, 1, 17, 14,    // 5
    6, 8, 16, 30, 17, 17, 14,    // 6
    31, 1, 2, 4, 8, 8, 8,        // 7
    14, 17, 17, 14, 17, 17, 14,  // 8
    14, 17, 17, 15, 1, 2, 12,    // 9
    14, 17, 16, 16, 16, 17, 14,  // C
    14, 17, 17, 31, 17, 17, 17,  // A
    30, 17, 17, 30, 20, 18, 17,  // R
    31, 16, 16, 30, 16, 16, 31,  // E
    14, 17, 16, 23, 17, 17, 15,  // G
    17, 25, 21, 19, 17, 17, 17,  // N
    30, 17, 17, 17, 17, 17, 30,  // D
    14, 17, 17, 17, 17, 17, 14,  // O
    24, 25, 2, 4, 8, 19, 3);     // %

const int kWord[10] = int[](10, 11, 12, 12, 13, 14, 11, 15, 16, 17); // CARREGANDO

float hash(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

// Magenta to violet to cyan, x from 0 to 1 and around.
vec3 neon(float x)
{
    x = fract(x);
    vec3 a = vec3(1.0, 0.22, 0.62);
    vec3 b = vec3(0.58, 0.32, 1.0);
    vec3 c = vec3(0.18, 0.86, 1.0);
    if (x < 1.0 / 3.0)
        return mix(a, b, x * 3.0);
    if (x < 2.0 / 3.0)
        return mix(b, c, x * 3.0 - 1.0);
    return mix(c, a, x * 3.0 - 2.0);
}

// Glyph g's dot coverage at c, in dot cells from its top left corner.
float glyph(int g, vec2 c, float aa)
{
    if (c.x < 0.0 || c.y < 0.0 || c.x >= 5.0 || c.y >= 7.0)
        return 0.0;
    ivec2 cell = ivec2(floor(c));
    int row = kGlyphs[g * 7 + cell.y];
    if (((row >> (4 - cell.x)) & 1) == 0)
        return 0.0;
    vec2 f = abs(fract(c) - 0.5);
    float d = length(max(f - 0.26, 0.0)) - 0.17;
    return 1.0 - smoothstep(-aa, aa, d);
}

// A line of `count` glyphs centred at `centre`, `cell` high a dot; which
// glyph each is comes from `which` (0: the word, 1: the percentage).
float textLine(vec2 p, vec2 centre, float cell, int count, int which, int percent, int digits, float soft)
{
    float width = float(count * 6 - 1) * cell;
    vec2 c = (p - centre + vec2(width * 0.5, -3.5 * cell)) / cell;
    c.y = -c.y;
    int i = int(floor(c.x / 6.0));
    if (i < 0 || i >= count)
        return 0.0;
    int g;
    if (which == 0)
        g = kWord[i];
    else if (i < digits)
    {
        int div = 1;
        for (int k = 0; k < digits - 1 - i; ++k)
            div *= 10;
        g = (percent / div) % 10;
    }
    else
        g = 18;
    float aa = max(0.6 / (cell * screen.y), soft);
    return glyph(g, vec2(c.x - float(i) * 6.0, c.y), aa);
}

float box(vec2 p, vec2 half_, float r)
{
    vec2 q = abs(p) - half_ + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main()
{
    float t = params.x;
    float progress = clamp(params.y, 0.0, 1.0);
    float px = 1.0 / screen.y;
    vec2 p = (gl_FragCoord.xy - 0.5 * screen.xy) / screen.y;
    p.y = -p.y;

    // The sky: deep violet, lighter toward the horizon, a few stars.
    const float horizon = -0.04;
    float sky = clamp((p.y - horizon) * 1.6, 0.0, 1.0);
    vec3 col = mix(vec3(0.16, 0.05, 0.22), vec3(0.03, 0.02, 0.08), sky);
    vec2 starCell = floor(gl_FragCoord.xy / 3.0);
    float star = step(0.9965, hash(starCell)) * sky;
    col += star * (0.45 + 0.55 * sin(t * 2.0 + hash(starCell + 7.0) * kTau)) * vec3(0.8, 0.85, 1.0);

    // The floor: a grid toward the viewer, the far lines fading out.
    if (p.y < horizon)
    {
        float depth = 0.32 / (horizon - p.y);
        vec2 g = vec2(p.x * depth * 3.0, depth * 3.0 + t * 1.6);
        vec2 w = fwidth(g);
        vec2 d = abs(fract(g - 0.5) - 0.5);
        vec2 lines = 1.0 - smoothstep(w * 0.35, w * 1.6, d);
        float line = max(lines.x, lines.y);
        float near = clamp(1.8 / depth, 0.0, 1.0);
        vec3 lineColor = mix(vec3(0.2, 0.75, 1.0), vec3(1.0, 0.25, 0.65), near);
        col = mix(col, vec3(0.05, 0.01, 0.09), 0.6);
        col += lineColor * line * near * 0.75;
    }
    // A dark band under the words and the bar, so the grid stays behind them.
    col *= 1.0 - 0.7 * exp(-pow((p.y + 0.255) / 0.085, 2.0)) * exp(-pow(p.x / 0.55, 4.0));
    // The horizon's glow.
    col += vec3(1.0, 0.3, 0.7) * exp(-abs(p.y - horizon) * 38.0) * 0.55;

    // The emblem: a glow, a ring of spectrum bars, two turning arcs, a core
    // beating at 120 bpm.
    vec2 centre = vec2(0.0, 0.14);
    vec2 q = p - centre;
    float r = length(q);
    float a = atan(q.y, q.x);
    float beat = exp(-fract(t * 2.0) * 5.0);
    col += vec3(0.55, 0.2, 0.9) * exp(-r * r * 26.0) * (0.35 + 0.15 * beat);

    const float bars = 72.0;
    float slot = (a / kTau + 0.5) * bars;
    float id = floor(slot);
    float barHalf = 0.32 * kTau * r / bars;
    float level = 0.5 + 0.5 * sin(t * 3.1 + id * 0.61) * sin(t * 1.7 - id * 1.27 + sin(id * 0.37 + t));
    level = 0.25 + 0.75 * level * level + 0.35 * beat;
    float inner = 0.118;
    float len = 0.012 + 0.07 * level;
    float along = r - inner;
    float barD = max(abs(fract(slot) - 0.5) * kTau * r / bars - barHalf, max(-along, along - len));
    float bar = 1.0 - smoothstep(-px, px, barD);
    vec3 barColor = neon(id / bars + t * 0.05);
    col = mix(col, barColor * (0.7 + 0.6 * clamp(along / len, 0.0, 1.0)), bar);
    col += barColor * exp(-max(barD, 0.0) * 160.0) * 0.18;

    float spin = a + t * 1.4;
    float arcs = smoothstep(0.08, 0.12, abs(fract(spin / kTau * 5.0) - 0.5));
    float ringD = abs(r - 0.098) - 0.0045;
    float ring = (1.0 - smoothstep(-px, px, ringD)) * arcs;
    vec3 ringColor = neon(spin / kTau);
    col = mix(col, ringColor * 1.3, ring);
    col += ringColor * exp(-max(ringD, 0.0) * 90.0) * arcs * 0.45;

    float spin2 = a - t * 2.2;
    float arcs2 = smoothstep(0.18, 0.24, abs(fract(spin2 / kTau * 3.0) - 0.5));
    float ring2D = abs(r - 0.078) - 0.0022;
    col = mix(col, vec3(0.9, 0.95, 1.0), (1.0 - smoothstep(-px, px, ring2D)) * arcs2 * 0.85);

    float coreR = 0.034 + 0.008 * beat;
    float coreD = r - coreR;
    vec3 coreColor = mix(vec3(1.0, 0.35, 0.75), vec3(1.0, 0.9, 1.0), clamp(1.0 - r / coreR, 0.0, 1.0));
    col = mix(col, coreColor, 1.0 - smoothstep(-px, px, coreD));
    col += vec3(1.0, 0.35, 0.75) * exp(-max(coreD, 0.0) * 40.0) * (0.25 + 0.5 * beat);

    // CARREGANDO, three dots after it filling in turn.
    float cell = 0.0058;
    float word = textLine(p, vec2(-0.012, -0.2), cell, 10, 0, 0, 0, 0.0);
    float wordGlow = textLine(p, vec2(-0.012, -0.2), cell, 10, 0, 0, 0, 0.9);
    vec3 wordColor = mix(vec3(0.95, 0.9, 1.0), vec3(1.0, 0.6, 0.9), 0.5 + 0.5 * sin(t * 2.0 + p.x * 6.0));
    col += vec3(1.0, 0.35, 0.8) * wordGlow * 0.35;
    col = mix(col, wordColor, word);
    float wordEnd = -0.012 + 59.0 * cell * 0.5;
    for (int i = 0; i < 3; ++i)
    {
        vec2 dot_ = vec2(wordEnd + cell * (2.4 + float(i) * 2.2), -0.2 - 3.0 * cell);
        float on = step(float(i) / 4.0, fract(t * 0.8)) * 0.85 + 0.15;
        float d = length(p - dot_) - cell * 0.42;
        col = mix(col, wordColor, (1.0 - smoothstep(-px, px, d)) * on);
    }

    // The bar: a dark track, the fill in the neon colours with a shine
    // running along it, and its glow.
    vec2 barCentre = vec2(0.0, -0.262);
    vec2 barHalfSize = vec2(0.3, 0.0075);
    vec2 b = p - barCentre;
    float trackD = box(b, barHalfSize, barHalfSize.y);
    float track = 1.0 - smoothstep(-px, px, trackD);
    col = mix(col, vec3(0.1, 0.06, 0.16), track * 0.85);
    col = mix(col, vec3(0.45, 0.3, 0.6), (1.0 - smoothstep(0.0, px * 1.5, abs(trackD))) * 0.5);
    float fillEnd = -barHalfSize.x + 2.0 * barHalfSize.x * progress;
    float fillMask = 1.0 - smoothstep(fillEnd - px, fillEnd + px, b.x);
    vec3 fillColor = neon(0.0 + (b.x / barHalfSize.x * 0.5 + 0.5) * 0.66);
    float shine = exp(-pow((b.x - mix(-barHalfSize.x, fillEnd, fract(t * 0.6))) * 18.0, 2.0));
    float inside = 1.0 - smoothstep(-px, px, box(b, barHalfSize - vec2(0.002), barHalfSize.y - 0.002));
    col = mix(col, fillColor * (1.0 + 0.8 * shine), inside * fillMask);
    col += fillColor * exp(-max(trackD, 0.0) * 120.0) * fillMask * 0.35 * step(0.0, trackD);

    // The percentage under it.
    int percent = int(floor(progress * 100.0 + 0.5));
    int digits = percent >= 100 ? 3 : (percent >= 10 ? 2 : 1);
    float pct = textLine(p, vec2(0.0, -0.308), 0.0042, digits + 1, 1, percent, digits, 0.0);
    col = mix(col, vec3(0.75, 0.7, 0.85), pct);

    // A vignette, a little grain, the opening fade.
    vec2 v = p * vec2(0.9, 1.4);
    col *= 1.0 - 0.45 * dot(v, v);
    col += (hash(gl_FragCoord.xy + fract(t) * 91.0) - 0.5) * 0.025;
    col *= params.w;
    outColor = vec4(max(col, 0.0), params.z);
}
