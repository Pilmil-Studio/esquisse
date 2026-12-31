#pragma once
// Sources GLSL ES 3.00 pour GlesRenderBackend.

namespace esquisse::gles_shaders {

// Un shader est une suite de morceaux terminée par nullptr, donnée telle quelle à glShaderSource (le premier commence
// par la ligne #version). Morceaux communs ci-dessous. Les blocs sous ESQ_EXTENDED n'existent que dans la
// variante « dynamique étendue » (pointe image, seconde pointe, bruit de contour), compilée à la première brosse qui
// s'en sert : le programme du trait courant n'en porte aucun coût.

inline constexpr const char* kGlslShiftColour = R"(
// Même conversion que StrokeBuilder::shiftColour (TSL), y compris l'arrondi à l'octet.
vec3 shiftColour(vec3 rgb, vec3 amp, vec3 rnd) {
    float maxC = max(rgb.r, max(rgb.g, rgb.b));
    float minC = min(rgb.r, min(rgb.g, rgb.b));
    float delta = maxC - minC;
    float l = 0.5 * (maxC + minC);
    float s = 0.0;
    float h = 0.0;
    if (delta > 1e-6) {
        s = delta / (1.0 - abs(2.0 * l - 1.0));
        if (maxC == rgb.r) {
            float q = (rgb.g - rgb.b) / delta;
            h = 60.0 * (q - 6.0 * trunc(q / 6.0)); // fmod du C : reste tronqué
        } else if (maxC == rgb.g) {
            h = 60.0 * ((rgb.b - rgb.r) / delta + 2.0);
        } else {
            h = 60.0 * ((rgb.r - rgb.g) / delta + 4.0);
        }
        if (h < 0.0) {
            h += 360.0;
        }
    }
    h = mod(h + rnd.x * amp.x * 180.0 + 360.0, 360.0);
    s = clamp(s + rnd.y * amp.y, 0.0, 1.0);
    l = clamp(l + rnd.z * amp.z, 0.0, 1.0);
    float c = (1.0 - abs(2.0 * l - 1.0)) * s;
    float hp = h / 60.0;
    float x = c * (1.0 - abs(hp - 2.0 * floor(hp / 2.0) - 1.0));
    float m = l - 0.5 * c;
    vec3 o = vec3(0.0);
    if (h < 60.0) { o = vec3(c, x, 0.0); }
    else if (h < 120.0) { o = vec3(x, c, 0.0); }
    else if (h < 180.0) { o = vec3(0.0, c, x); }
    else if (h < 240.0) { o = vec3(0.0, x, c); }
    else if (h < 300.0) { o = vec3(x, 0.0, c); }
    else { o = vec3(c, 0.0, x); }
    return floor(clamp(o + m, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
}
)";

// Indice du tampon dans le trait (bruit de contour) et repère de la pointe, toujours rempli même pour un tampon rond.
inline constexpr const char* kGlslDabIndexVert = R"(
#ifdef ESQ_EXTENDED
layout(location = 5) in highp uint aDabIndex;
uniform highp uint uSeed16;       // 16 bits bas de la graine du trait
flat out vec3 vTipFrame;          // cos(angle), sin(angle), 1 / aspect
flat out float vNoisePhase;

void emitDabDynamics(vec2 shape) {
    vTipFrame = vec3(cos(shape.x), sin(shape.x), (shape.y < 1.0) ? 1.0 / max(shape.y, 0.05) : 1.0);
    vNoisePhase = float((uSeed16 ^ aDabIndex) & 0xFFFFu) * 0.001;
}
#endif
)";

// Mêmes formules que pixel_math::dabCoverage et pixel_math::dabDistance.
inline constexpr const char* kGlslDabCoverage = R"(
float dabCoverage(float dist, float radius, float hardness) {
    if (radius <= 0.0 || dist >= radius) {
        return 0.0;
    }
    float h = clamp(hardness, 0.0, 1.0);
    float innerR = radius * h;
    if (dist <= innerR) {
        return 1.0;
    }
    float span = radius - innerR;
    if (span <= 0.0) {
        return 1.0;
    }
    float t = clamp((dist - innerR) / span, 0.0, 1.0);
    return 1.0 - (t * t * (3.0 - 2.0 * t));
}

// frame : cos(angle), sin(angle), 1 / aspect ; frame.z = 0 : tampon rond.
float dabDistance(int shape, vec3 frame, float radius, vec2 p) {
    float dist = length(p);
    if (frame.z > 0.0) {
        float u = p.x * frame.x + p.y * frame.y;
        float v = (-p.x * frame.y + p.y * frame.x) * frame.z;
        dist = length(vec2(u, v));
        if (shape == 1) {
            float r = max(radius, 0.5);
            float stripe = 0.5 + 0.5 * sin((v / r) * 20.0);
            dist = max(abs(u), abs(v)) + stripe * r * 0.25;
        } else if (shape == 2) {
            dist = max(abs(u), abs(v)) * 0.85 + dist * 0.15;
        } else if (shape == 3) {
            float grain = 0.5 + 0.5 * sin(u * 1.7) * cos(v * 2.3);
            dist += grain * max(radius, 0.5) * 0.30;
        }
    }
    return dist;
}
)";

// Couverture complète d'un tampon : mêmes étapes et même ordre que CpuRenderBackend::computeDabCoverage.
inline constexpr const char* kGlslDabDynamics = R"(
#ifdef ESQ_EXTENDED
uniform float uContourNoise;
uniform int uHasTip;
uniform sampler2D uTipTex;        // alpha de la pointe, R8, 256×256 au plus
uniform int uTipMip;              // expérimentation : niveau choisi d'après le rayon du tampon
uniform int uDualShape;           // < 0 : pas de seconde pointe
uniform float uDualScale;
uniform float uDualStrength;
uniform float uDualGrain;         // grain du papier dans la seconde pointe (0 : aucun)
uniform float uDualGrainScale;
flat in vec3 vTipFrame;
flat in float vNoisePhase;
#endif

float fullCoverage(int shape, vec3 frame, float radius, float hardness, vec2 p) {
    float dist = dabDistance(shape, frame, radius, p);
#ifdef ESQ_EXTENDED
    if (uContourNoise > 0.0) {
        float theta = (p.x == 0.0 && p.y == 0.0) ? 0.0 : atan(p.y, p.x);   // atan(0, 0) est indéfini en GLSL
        float n = 0.5 + 0.5 * sin(theta * 7.0 + vNoisePhase) * cos(theta * 13.0 - vNoisePhase * 1.7);
        dist += uContourNoise * radius * 0.25 * n;
    }
#endif
    float cov = dabCoverage(dist, radius, hardness);
#ifdef ESQ_EXTENDED
    if (cov <= 0.0) {
        return 0.0;
    }
    if (uHasTip != 0) {
        vec2 q = vec2(p.x * vTipFrame.x + p.y * vTipFrame.y,
                      (-p.x * vTipFrame.y + p.y * vTipFrame.x) * vTipFrame.z) / radius;
        if (abs(q.x) > 1.0 || abs(q.y) > 1.0) {
            return 0.0;
        }
        vec2 sz = vec2(textureSize(uTipTex, 0));
        float lod = (uTipMip != 0) ? max(0.0, log2(sz.x / max(2.0 * radius, 1.0))) : 0.0;
        cov *= textureLod(uTipTex, ((q * 0.5 + 0.5) * (sz - 1.0) + 0.5) / sz, lod).r;
    }
    if (uDualShape >= 0) {
        float r2 = max(0.5, radius * uDualScale);
        float dualCov = dabCoverage(dabDistance(uDualShape, vTipFrame, r2, p), r2, hardness);
        if (uDualGrain > 0.0) {
            float grain = textureLod(uPaperTex, vCanvasPos / (256.0 * uDualGrainScale), 0.0).r;
            dualCov *= (1.0 - uDualGrain) + uDualGrain * grain;
        }
        cov *= (1.0 - uDualStrength) + uDualStrength * dualCov;
    }
#endif
    return cov;
}
)";

// Clonage : pixel source = centre du pixel de toile + décalage, sans interpolation ; replié sur un axe raccordé, 0 hors
// toile sinon (comme CpuRenderBackend::sampleClonePixel).
inline constexpr const char* kGlslCloneFetch = R"(
uniform sampler2D uCloneTex;
uniform vec2 uCloneOffset;
uniform ivec2 uCloneWrap;

float cloneWrapAxis(float v, float size) {
    v -= size * floor(v / size);
    // La division GPU n'est pas exacte : ramener un résultat tombé sur une borne.
    return (v >= size) ? v - size : ((v < 0.0) ? v + size : v);
}

vec4 cloneAt(vec2 pixelCentre) {
    vec2 sz = vec2(textureSize(uCloneTex, 0));
    vec2 p = floor(pixelCentre + uCloneOffset);
    if (uCloneWrap.x != 0) {
        p.x = cloneWrapAxis(p.x, sz.x);
    }
    if (uCloneWrap.y != 0) {
        p.y = cloneWrapAxis(p.y, sz.y);
    }
    if (p.x < 0.0 || p.y < 0.0 || p.x >= sz.x || p.y >= sz.y) {
        return vec4(0.0);
    }
    return texelFetch(uCloneTex, ivec2(p), 0);
}
)";

// Gomme « mie de pain » (cf. pixel_math::grainLift) : part retirée pour une opacité de gommage a au pixel de toile c.
inline constexpr const char* kGlslGrainLift = R"(
uniform sampler2D uPaperTex;

float grainLift(float a, vec2 c) {
    float g = texelFetch(uPaperTex, ivec2(floor(c)) & 255, 0).r;
    float over = max(0.0, g - clamp(1.0 - a * 1.15, 0.0, 1.0) + 0.15);
    float peaks = over * (0.5 + a) * clamp(over / 0.15, 0.0, 1.0);
    return clamp(max(0.2 * a * g, peaks) * min(1.0, a * 10.0), 0.0, 1.0);
}
)";

// Mélange pigmentaire spectral (cf. pixel_math::spectralMix), sRGB 0..1.
inline constexpr const char* kGlslSpectral = R"(
vec3 spectralLin(vec3 x) {
    return mix(x / 12.92, pow((x + 0.055) / 1.055, vec3(2.4)), vec3(greaterThan(x, vec3(0.04045))));
}
vec4 spectralUp(vec3 c) {
    return vec4(c.b, 0.6 * c.g + 0.4 * c.b, 0.6 * c.g + 0.4 * c.r, c.r);
}
vec3 spectralDown(vec4 s) {
    return vec3(s.w, 0.5 * (s.y - 0.4 * s.x) / 0.6 + 0.5 * (s.z - 0.4 * s.w) / 0.6, s.x);
}
vec3 spectralMix(vec3 a, vec3 b, float t) {
    vec3 la = spectralLin(clamp(a, 0.0, 1.0));
    vec3 lb = spectralLin(clamp(b, 0.0, 1.0));
    vec4 sa = clamp(spectralUp(la), 0.02, 1.0);
    vec4 sb = clamp(spectralUp(lb), 0.02, 1.0);
    vec4 ks = mix((1.0 - sa) * (1.0 - sa) / (2.0 * sa), (1.0 - sb) * (1.0 - sb) / (2.0 * sb), t);
    vec4 sm = 1.0 / (1.0 + ks + sqrt(ks * ks + 2.0 * ks));
    vec3 km = spectralDown(sm) + (1.0 - t) * (la - spectralDown(sa)) + t * (lb - spectralDown(sb));
    vec3 v = clamp(0.3 * mix(la, lb, t) + 0.7 * km, 0.0, 1.0);
    return mix(v * 12.92, 1.055 * pow(v, vec3(1.0 / 2.4)) - 0.055, vec3(greaterThan(v, vec3(0.0031308))));
}
)";

inline constexpr const char* kGlslApplyWet = R"(
uniform vec3 uStrokeColor;
uniform float uStrokeOpacity;
uniform int uStrokeErase;
uniform int uStrokeAlphaLock;
uniform int uStrokePigment;
uniform int uStrokeSource;     // 0 : couleur unie ; 1 : gigue de couleur (uWetColTex) ; 2 : clonage (uCloneTex)
uniform sampler2D uWetColTex;  // voir kCommitWetFrag

// Trait en cours sur le calque actif, au point de toile c : couleur unie, gigue de couleur ou clonage.
vec4 applyWetToActive(vec4 act, float w, vec2 c) {
    float wa = clamp(w * uStrokeOpacity, 0.0, 1.0);
    if (wa <= 0.0) {
        return act;
    }
    if (uStrokeErase != 0) {
        if (uStrokeAlphaLock != 0) {
            return act;
        }
        return act * (1.0 - (uStrokeErase == 2 ? grainLift(wa, c) : wa));
    }
    if (uStrokeSource == 2) {
        vec4 src = cloneAt(floor(c) + 0.5) * wa;
        if (uStrokeAlphaLock != 0) {
            return vec4(src.rgb * act.a + act.rgb * (1.0 - src.a), act.a);
        }
        return src + act * (1.0 - src.a);
    }
    vec3 strokeCol = uStrokeColor;
    if (uStrokeSource == 1) {
        vec4 p = texelFetch(uWetColTex, clamp(ivec2(floor(c)), ivec2(0), textureSize(uWetColTex, 0) - 1), 0);
        if (p.a > 0.0) {
            strokeCol = clamp(p.rgb / p.a, 0.0, 1.0);
        }
    }
    if (uStrokePigment != 0) {
        if (act.a <= 0.0) {
            if (uStrokeAlphaLock != 0) {
                return act;
            }
            return vec4(strokeCol * wa, wa);
        }
        // Le dessous est quantifié en 8 bits prémultipliés : sa couleur dé-prémultipliée n'est connue qu'à
        // 0,75/(255*alpha) près. Si elle est dans ce bruit de la couleur du trait, c'est la même couleur : on la
        // recale dessus, sinon le liseré à faible alpha se fige quand le trait repasse (cf. PixelMath.hpp).
        float snapE = 0.75 / (255.0 * act.a);
        vec3 dstRaw = clamp(act.rgb / act.a, 0.0, 1.0);
        vec3 dstSrgb = mix(dstRaw, strokeCol, vec3(lessThanEqual(abs(dstRaw - strokeCol), vec3(snapE))));
        if (uStrokePigment == 2) {
            float alpha = (uStrokeAlphaLock != 0) ? act.a : (act.a + wa * (1.0 - act.a));
            return vec4(spectralMix(dstSrgb, strokeCol, wa) * alpha, alpha);
        }
        vec3 rd = clamp(pow(dstSrgb, vec3(2.2)), vec3(0.001), vec3(1.0));
        vec3 rs = clamp(pow(clamp(strokeCol, 0.0, 1.0), vec3(2.2)), vec3(0.001), vec3(1.0));
        vec3 ksd = (1.0 - rd) * (1.0 - rd) / (2.0 * rd);
        vec3 kss = (1.0 - rs) * (1.0 - rs) / (2.0 * rs);
        vec3 ks = mix(ksd, kss, wa);
        vec3 rLin = clamp(1.0 / (1.0 + ks + sqrt(ks * ks + 2.0 * ks)), 0.0, 1.0);
        vec3 rSrgb = pow(rLin, vec3(1.0 / 2.2));
        float outA = (uStrokeAlphaLock != 0) ? act.a : (act.a + wa * (1.0 - act.a));
        return vec4(rSrgb * outA, outA);
    }
    vec3 srgb = strokeCol * wa;
    if (uStrokeAlphaLock != 0) {
        if (act.a <= 0.0) {
            return act;
        }
        return vec4(srgb * act.a + act.rgb * (1.0 - wa), act.a);
    }
    return vec4(srgb, wa) + act * (1.0 - wa);
}
)";

inline constexpr const char* kStampWetVert[] = {R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aDab; // x, y, radius, flow
layout(location = 3) in uint aTipShape;
layout(location = 2) in vec2 aShape; // angle du grand axe, aspect (petit axe / grand axe)
layout(location = 4) in vec3 aJitter; // Dab::colourJitter (int8 normalisé : octet / 127, dans [-1, 1])

uniform vec2 uCanvasSize;
uniform int uJitterOn;       // 0 = pas de gigue de couleur : le calcul de teinte est sauté
uniform vec3 uBaseColour;    // couleur du trait (RVB 0..1)
uniform vec3 uJitterAmp;     // amplitudes teinte / saturation / luminosité, bornées à [0, 1]

out vec2 vLocal;
out vec2 vCanvasPos;
out float vRadius;
out float vFlow;
flat out highp int vTipShape;
flat out vec3 vColour; // couleur du tampon après gigue (passe couleur de stampWet)
out vec3 vFrame; // cos(angle), sin(angle), 1 / aspect ; 0 = tampon rond

)", kGlslShiftColour, kGlslDabIndexVert, R"(
void main() {
    vTipShape = int(aTipShape);
    vColour = (uJitterOn != 0) ? shiftColour(uBaseColour, uJitterAmp, aJitter) : uBaseColour;
    float r = aDab.z;
    float flow = clamp(aDab.w, 0.0, 1.0);
    if (r <= 0.0 || flow <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        vLocal = vec2(0.0);
        vCanvasPos = vec2(0.0);
        vRadius = 0.0;
        vFlow = 0.0;
        vFrame = vec3(0.0);
#ifdef ESQ_EXTENDED
        emitDabDynamics(aShape);
#endif
        return;
    }
    float padR = ((vTipShape == 1 || vTipShape == 2) ? r * 1.414214 : r) + 0.5;
    vec2 local = (aPos * 2.0 - 1.0) * padR;
    vec2 pos = aDab.xy + local;
    vec2 ndc = (pos / uCanvasSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vLocal = local;
    vCanvasPos = pos;
    vRadius = r;
    vFlow = flow;
#ifdef ESQ_EXTENDED
    emitDabDynamics(aShape);
#endif
    vFrame = (aShape.y < 1.0 || vTipShape != 0) ? vec3(cos(aShape.x), sin(aShape.x), 1.0 / max(aShape.y, 0.05)) : vec3(0.0);
}
)", nullptr};

inline constexpr const char* kStampWetFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform float uHardness;
uniform float uGrainStrength;
uniform sampler2D uPaperTex;
uniform int uColourPass; // 1 : écrit la couleur prémultipliée (RVB) et la couverture (A) au lieu de la couverture seule

in vec2 vLocal;
in vec2 vCanvasPos;
in float vRadius;
in float vFlow;
flat in highp int vTipShape;
flat in vec3 vColour;
in vec3 vFrame;

out vec4 fragColor;

)", kGlslDabCoverage, kGlslDabDynamics, R"(
void main() {
    float cov = fullCoverage(vTipShape, vFrame, vRadius, uHardness, vLocal);
    if (cov <= 0.0) {
        discard;
    }
    if (uGrainStrength > 0.0) {
        float grain = texture(uPaperTex, vCanvasPos / 256.0).r;
        cov *= mix(1.0, grain, clamp(uGrainStrength, 0.0, 1.0));
    }
    float c = clamp(cov * vFlow, 0.0, 1.0);
    if (c <= 0.0) {
        discard;
    }
    fragColor = (uColourPass != 0) ? vec4(vColour * c, c) : vec4(c, 0.0, 0.0, 1.0);
}
)", nullptr};

inline constexpr const char* kCanvasRectVert[] = {R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;

uniform vec4 uDstRect;    // x0, y0, w, h en pixels de toile
uniform vec2 uCanvasSize;
uniform vec4 uUvRect;     // u0, v0, du, dv

out vec2 vUv;

void main() {
    vec2 pos = uDstRect.xy + aPos * uDstRect.zw;
    vec2 ndc = (pos / uCanvasSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = uUvRect.xy + aPos * uUvRect.zw;
}
)", nullptr};

inline constexpr const char* kCommitWetFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uWetTex;
uniform sampler2D uSelTex;     // couverture de sélection R8, pleine toile (peindre dans la sélection)
uniform int uHasSel;
uniform vec3 uColor;
uniform float uOpacity;
uniform int uErase;
uniform sampler2D uWetColTex;  // gigue de couleur : RVB prémultiplié par la couverture cumulée, couverture en A
uniform int uHasWetCol;
uniform int uClone;            // 1 : le trait reprend les pixels de la source décalés de uCloneOffset

in vec2 vUv;

out vec4 fragColor;
)", kGlslCloneFetch, kGlslGrainLift, R"(
void main() {
    float w = texture(uWetTex, vUv).r;
    if (uHasSel != 0) {
        w *= texture(uSelTex, vUv).r;
    }
    float a = clamp(w * uOpacity, 0.0, 1.0);
    if (a <= 0.0) {
        discard;
    }
    if (uErase != 0) {
        fragColor = vec4(0.0, 0.0, 0.0, uErase == 2 ? grainLift(a, gl_FragCoord.xy) : a);
    } else if (uClone != 0) {
        fragColor = cloneAt(gl_FragCoord.xy) * a;
    } else if (uHasWetCol != 0) {
        vec4 p = texture(uWetColTex, vUv);
        fragColor = vec4(clamp(p.rgb / max(p.a, 1e-4), 0.0, 1.0) * a, a);
    } else {
        fragColor = vec4(uColor * a, a);
    }
}
)", nullptr};

inline constexpr const char* kCommitWetPigmentFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uWetTex;
uniform sampler2D uSelTex;     // couverture de sélection R8, pleine toile (peindre dans la sélection)
uniform int uHasSel;
uniform sampler2D uDstTex;
uniform ivec2 uDstOrigin;
uniform vec3 uColor;
uniform float uOpacity;
uniform int uAlphaLock;
uniform sampler2D uWetColTex;  // voir kCommitWetFrag
uniform int uHasWetCol;
uniform int uSpectral;

in vec2 vUv;

out vec4 fragColor;
)", kGlslSpectral, R"(
void main() {
    vec3 col = uColor;
    if (uHasWetCol != 0) {
        vec4 p = texture(uWetColTex, vUv);
        col = clamp(p.rgb / max(p.a, 1e-4), 0.0, 1.0);
    }
    float w = texture(uWetTex, vUv).r;
    if (uHasSel != 0) {
        w *= texture(uSelTex, vUv).r;
    }
    float t = clamp(w * uOpacity, 0.0, 1.0);
    if (t <= 0.0) {
        discard;
    }
    vec4 d = texelFetch(uDstTex, ivec2(gl_FragCoord.xy) - uDstOrigin, 0);
    if (d.a <= 0.0) {
        if (uAlphaLock != 0) {
            discard;
        }
        fragColor = vec4(col * t, t);
        return;
    }
    // Recalage sur la couleur du trait dans le bruit de quantification du dessous (cf. PixelMath.hpp).
    float snapE = 0.75 / (255.0 * d.a);
    vec3 dstRaw = clamp(d.rgb / d.a, 0.0, 1.0);
    vec3 dstSrgb = mix(dstRaw, col, vec3(lessThanEqual(abs(dstRaw - col), vec3(snapE))));
    if (uSpectral != 0) {
        float alpha = (uAlphaLock != 0) ? d.a : (d.a + t * (1.0 - d.a));
        fragColor = vec4(spectralMix(dstSrgb, col, t) * alpha, alpha);
        return;
    }
    vec3 rd = clamp(pow(dstSrgb, vec3(2.2)), vec3(0.001), vec3(1.0));
    vec3 rs = clamp(pow(clamp(col, 0.0, 1.0), vec3(2.2)), vec3(0.001), vec3(1.0));
    vec3 ksd = (1.0 - rd) * (1.0 - rd) / (2.0 * rd);
    vec3 kss = (1.0 - rs) * (1.0 - rs) / (2.0 * rs);
    vec3 ks = mix(ksd, kss, t);
    vec3 rLin = clamp(1.0 / (1.0 + ks + sqrt(ks * ks + 2.0 * ks)), 0.0, 1.0);
    vec3 rSrgb = pow(rLin, vec3(1.0 / 2.2));
    float outA = (uAlphaLock != 0) ? d.a : (d.a + t * (1.0 - d.a));
    fragColor = vec4(rSrgb * outA, outA);
}
)", nullptr};

inline constexpr const char* kCompositeNormalFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uSrcTex;
uniform sampler2D uMaskTex;    // masque de groupe R8 256×256 (pop d'un groupe isolé)
uniform int uHasMask;
uniform float uOpacity;

in vec2 vUv;

out vec4 fragColor;

void main() {
    vec4 s = texture(uSrcTex, vUv);
    if (uHasMask != 0) {
        // Masque d'abord, arrondi à l'octet comme mul255 du rendu CPU.
        s = floor(s * 255.0 * texture(uMaskTex, vUv).r + 0.5) / 255.0;
    }
    fragColor = s * uOpacity;
}
)", nullptr};

// Fusion de deux pixels prémultipliés, partagée par la composition et l'affichage direct du calque actif.
inline constexpr const char* kGlslBlend = R"(
// Fonctions W3C Compositing Level 1 (couleurs non prémultipliées) : mêmes formules que PixelMath.hpp.
float blendLum(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

vec3 blendClipColor(vec3 c) {
    float l = blendLum(c);
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    if (n < 0.0 && l > n) {
        c = l + (c - l) * (l / (l - n));
    }
    if (x > 1.0 && x > l) {
        c = l + (c - l) * ((1.0 - l) / (x - l));
    }
    return c;
}

vec3 blendSetLum(vec3 c, float l) {
    return blendClipColor(c + (l - blendLum(c)));
}

float blendSat(vec3 c) {
    return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
}

vec3 blendSetSat(vec3 c, float s) {
    float mn = min(min(c.r, c.g), c.b);
    float mx = max(max(c.r, c.g), c.b);
    if (mx > mn) {
        return (c - mn) * (s / (mx - mn));
    }
    return vec3(0.0);
}

// B(Cb, Cs) des modes 6 à 16 (Addition exclue : elle s'ajoute en prémultiplié, voir main).
vec3 blendFunc(int mode, vec3 cb, vec3 cs) {
    if (mode == 6) {                       // Densité couleur - (ColorDodge)
        vec3 b = min(vec3(1.0), cb / max(vec3(1.0) - cs, vec3(1e-6)));
        b = mix(b, vec3(1.0), vec3(greaterThanEqual(cs, vec3(1.0))));
        return mix(b, vec3(0.0), vec3(lessThanEqual(cb, vec3(0.0))));
    } else if (mode == 8) {                // Lumière douce
        vec3 d = mix(sqrt(cb), ((16.0 * cb - 12.0) * cb + 4.0) * cb, vec3(lessThanEqual(cb, vec3(0.25))));
        vec3 lo = cb - (1.0 - 2.0 * cs) * cb * (1.0 - cb);
        vec3 hi = cb + (2.0 * cs - 1.0) * (d - cb);
        return mix(hi, lo, vec3(lessThanEqual(cs, vec3(0.5))));
    } else if (mode == 9) {                // Teinte
        return blendSetLum(blendSetSat(cs, blendSat(cb)), blendLum(cb));
    } else if (mode == 10) {               // Couleur
        return blendSetLum(cs, blendLum(cb));
    } else if (mode == 11) {               // Densité couleur + (ColorBurn)
        vec3 b = vec3(1.0) - min(vec3(1.0), (vec3(1.0) - cb) / max(cs, vec3(1e-6)));
        b = mix(b, vec3(0.0), vec3(lessThanEqual(cs, vec3(0.0))));
        return mix(b, vec3(1.0), vec3(greaterThanEqual(cb, vec3(0.9999))));
    } else if (mode == 12) {               // Lumière crue (HardLight)
        vec3 lo = cb * 2.0 * cs;
        vec3 s2 = 2.0 * cs - 1.0;
        vec3 hi = cb + s2 - cb * s2;
        return mix(hi, lo, vec3(lessThanEqual(cs, vec3(0.5))));
    } else if (mode == 13) {               // Différence
        return abs(cb - cs);
    } else if (mode == 14) {               // Exclusion
        return cb + cs - 2.0 * cb * cs;
    } else if (mode == 15) {               // Saturation
        return blendSetLum(blendSetSat(cb, blendSat(cs)), blendLum(cb));
    }
    return blendSetLum(cb, blendLum(cs)); // 16 : Luminosité
}

vec4 blendOver(vec4 s, vec4 d, int mode) {
    vec3 rgb;
    if (mode == 0) {
        rgb = s.rgb + d.rgb * (1.0 - s.a);
    } else if (mode == 1) {
        rgb = s.rgb * d.rgb + s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a);
    } else if (mode == 2) {
        rgb = s.rgb + d.rgb - s.rgb * d.rgb;
    } else if (mode == 3) {
        vec3 lo = 2.0 * s.rgb * d.rgb;
        vec3 hi = vec3(s.a * d.a) - 2.0 * (vec3(d.a) - d.rgb) * (vec3(s.a) - s.rgb);
        vec3 b = mix(hi, lo, lessThanEqual(2.0 * d.rgb, vec3(d.a)));
        rgb = b + s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a);
    } else if (mode == 4) {
        rgb = min(d.rgb * s.a, s.rgb * d.a) + s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a);
    } else if (mode == 5) {
        rgb = max(d.rgb * s.a, s.rgb * d.a) + s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a);
    } else if (mode == 7) {
        rgb = s.rgb + d.rgb;
    } else {
        // co = as (1 - ab) Cs + ab (1 - as) Cb + as ab B(Cb, Cs), couleurs dé-prémultipliées (cf. blendNonSep).
        vec3 cb = (d.a > 0.0) ? clamp(d.rgb / d.a, 0.0, 1.0) : vec3(0.0);
        vec3 cs = (s.a > 0.0) ? clamp(s.rgb / s.a, 0.0, 1.0) : vec3(0.0);
        rgb = s.a * d.a * blendFunc(mode, cb, cs) + s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a);
    }
    float a = s.a + d.a - s.a * d.a;
    return vec4(clamp(rgb, 0.0, 1.0), clamp(a, 0.0, 1.0));
}
)";

inline constexpr const char* kCompositeBlendFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uSrcTex;
uniform sampler2D uDstTex;
uniform sampler2D uClipTex;
uniform sampler2D uMaskTex;    // masque de groupe R8 256×256 (pop d'un groupe isolé)
uniform int uHasMask;
uniform float uOpacity;
uniform int uBlendMode;
uniform int uHasClipBase;

in vec2 vUv;

out vec4 fragColor;

)", kGlslBlend, R"(
void main() {
    vec4 s = texture(uSrcTex, vUv);
    if (uHasMask != 0) {
        s = floor(s * 255.0 * texture(uMaskTex, vUv).r + 0.5) / 255.0;
    }
    if (uHasClipBase != 0) {
        s *= texture(uClipTex, vUv).r;
    }
    s *= uOpacity;
    vec4 d = texture(uDstTex, vUv);

    fragColor = blendOver(s, d, uBlendMode);
}
)", nullptr};

inline constexpr const char* kFinalBeginFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uBelowTex;
uniform sampler2D uActiveTex;
uniform sampler2D uWetTex;
uniform sampler2D uSelTex;     // couverture de sélection R8, pleine toile (peindre dans la sélection)
uniform int uHasSel;
uniform sampler2D uClipBaseTex;
uniform float uActiveOpacity;
uniform int uActiveClipped;
uniform int uHasClipBaseTex;
uniform int uStage;               // 0 : below + actif (historique) ; 1 : below seul ; 2 : actif seul (source prémultipliée)
uniform int uMaskTarget;          // cible Masque : le calque est multiplié par le niveau du masque (canal R)
uniform sampler2D uMaskedLayerTex;

in vec2 vUv;

out vec4 fragColor;

// Masque humide limité à la sélection (peindre dans la sélection).
float wetAt(vec2 uv) {
    float w = texture(uWetTex, uv).r;
    if (uHasSel != 0) {
        w *= texture(uSelTex, uv).r;
    }
    return w;
}

)", kGlslCloneFetch, kGlslGrainLift, kGlslSpectral, kGlslApplyWet, R"(
void main() {
    if (uStage == 3) {
        fragColor = vec4(0.0);
        return;
    }
    if (uStage == 1) {
        fragColor = texture(uBelowTex, vUv);
        return;
    }
    vec4 col = (uStage == 2) ? vec4(0.0) : texture(uBelowTex, vUv);
    vec4 act = applyWetToActive(texture(uActiveTex, vUv), wetAt(vUv), vUv * vec2(textureSize(uActiveTex, 0)));
    if (uMaskTarget != 0) {
        act = texture(uMaskedLayerTex, vUv) * act.r;
    }
    if (uActiveClipped != 0) {
        float baseA = (uHasClipBaseTex != 0) ? texture(uClipBaseTex, vUv).r : 0.0;
        act *= baseA;
    }
    act *= uActiveOpacity;
    fragColor = act + col * (1.0 - act.a);
}
)", nullptr};

inline constexpr const char* kStampDirectFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uDstTex;
uniform sampler2D uSrcTex;
uniform sampler2D uSelTex;     // couverture de sélection R8, pleine toile (peindre dans la sélection)
uniform int uHasSel;
uniform ivec2 uDstOrigin;
uniform ivec2 uSrcOrigin;
uniform ivec2 uSrcSize;
uniform ivec2 uWrapShift;      // coordonnée brute − coordonnée de toile (axes raccordés), 0 sinon
uniform vec2 uDabCenter;
uniform float uRadius;
uniform float uHardness;
uniform float uFlow;
uniform float uStrength;
uniform vec2 uDelta;
uniform int uTipShape;
uniform vec3 uFrame; // cos(angle), sin(angle), 1 / aspect ; 0 = tampon rond

in vec2 vUv; // coordonnées exactes, brutes sur un axe raccordé

out vec4 fragColor;

)", kGlslDabCoverage, R"(
// La source copiée est déjà limitée à la toile sur les axes non raccordés : hors de la copie, transparent.
vec4 sampleSrcPixel(ivec2 c) {
    ivec2 loc = c - uSrcOrigin;
    if (loc.x < 0 || loc.y < 0 || loc.x >= uSrcSize.x || loc.y >= uSrcSize.y) {
        return vec4(0.0);
    }
    return texelFetch(uSrcTex, loc, 0);
}

void main() {
    ivec2 p = ivec2(floor(vUv));
    vec4 dst = texelFetch(uDstTex, p - uDstOrigin, 0);
    vec2 rel = (vec2(p) + 0.5) - uDabCenter;
    float dist = dabDistance(uTipShape, uFrame, uRadius, rel);
    float cov = dabCoverage(dist, uRadius, uHardness);
    float k = clamp(cov * uFlow * uStrength, 0.0, 1.0);
    if (uHasSel != 0) {
        k *= texelFetch(uSelTex, p - uWrapShift, 0).r;
    }
    if (k <= 0.0) {
        fragColor = dst;
        return;
    }
    vec2 f = vec2(p) - uDelta;
    ivec2 i0 = ivec2(floor(f));
    vec2 frac = f - vec2(i0);
    vec4 s00 = sampleSrcPixel(i0);
    vec4 s10 = sampleSrcPixel(i0 + ivec2(1, 0));
    vec4 s01 = sampleSrcPixel(i0 + ivec2(0, 1));
    vec4 s11 = sampleSrcPixel(i0 + ivec2(1, 1));
    vec4 srcVal = mix(mix(s00, s10, frac.x), mix(s01, s11, frac.x), frac.y);
    fragColor = mix(dst, srcVal, k);
}
)", nullptr};

inline constexpr const char* kPresentCanvasVert[] = {R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;

uniform mat3 uView;
uniform vec2 uCanvasSize;
uniform vec2 uViewportSize;

out vec2 vUv;

void main() {
    vec2 canvasPos = aPos * uCanvasSize;
    vec3 sp = uView * vec3(canvasPos, 1.0);
    vec2 screenPos = sp.xy / sp.z;
    vec2 ndc = vec2((screenPos.x / uViewportSize.x) * 2.0 - 1.0,
                    1.0 - (screenPos.y / uViewportSize.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = aPos;
}
)", nullptr};

inline constexpr const char* kPresentCanvasFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uBelowTex;
uniform sampler2D uActiveTex;
uniform sampler2D uWetTex;
uniform sampler2D uSelTex;     // couverture de sélection R8, pleine toile (peindre dans la sélection)
uniform int uHasSel;
uniform sampler2D uAboveTex;
uniform sampler2D uClipBaseTex;
uniform vec2 uCanvasSize;
uniform vec3 uPaperColor;
uniform float uPaperGrain;
uniform float uActiveOpacity;
uniform int uActiveClipped;
uniform int uHasClipBaseTex;
uniform int uFinalMode;
uniform int uActiveBlendMode;     // mode de fusion du calque actif, hors mode final
uniform int uMaskTarget;          // cible Masque : le calque affiché est multiplié par le niveau du masque (R)
uniform sampler2D uMaskedLayerTex;
uniform int uGrayscale;
uniform int uNegative;
uniform int uGridType;
uniform float uGridSpacing;
uniform vec4 uGridColor;
uniform vec4 uView2x2;    // (m00, m01, m10, m11)
uniform vec4 uInvView2x2; // (i00, i01, i10, i11)
uniform int uHasLift;             // aperçu de transformation : contenu soulevé
uniform sampler2D uLiftTex;
uniform vec2 uLiftTexSize;        // texels
uniform vec2 uLiftOrigin;         // pixels de toile
uniform float uLiftTexel;         // pixels de toile par texel
uniform vec4 uLiftInv;            // M⁻¹ : (a', b', c', d')
uniform vec2 uLiftInvT;           // M⁻¹ : (tx', ty')
uniform int uVeilMode;            // voile hors sélection : 0 aucun, 1 couverture au plus proche, 2 bilinéaire, 3 bilinéaire après M⁻¹
uniform sampler2D uVeilTex;       // couverture R8, pleine toile (indépendante de uSelTex)
uniform float uVeilAlpha;
uniform vec4 uVeilInv;            // M⁻¹ : (a', b', c', d')
uniform vec2 uVeilInvT;           // M⁻¹ : (tx', ty')

in vec2 vUv;

out vec4 fragColor;

// Masque humide limité à la sélection (peindre dans la sélection).
float wetAt(vec2 uv) {
    float w = texture(uWetTex, uv).r;
    if (uHasSel != 0) {
        w *= texture(uSelTex, uv).r;
    }
    return w;
}

)", kGlslCloneFetch, kGlslGrainLift, kGlslSpectral, kGlslApplyWet, kGlslBlend, R"(
vec4 liftFetch(ivec2 p) {
    if (p.x < 0 || p.y < 0 || p.x >= int(uLiftTexSize.x) || p.y >= int(uLiftTexSize.y)) {
        return vec4(0.0);
    }
    return texelFetch(uLiftTex, p, 0);
}

// Bilinéaire manuelle (texels hors texture = transparents), identique au rendu CPU de référence.
vec4 sampleLift(vec2 c) {
    vec2 o = vec2(uLiftInv.x * c.x + uLiftInv.z * c.y + uLiftInvT.x,
                  uLiftInv.y * c.x + uLiftInv.w * c.y + uLiftInvT.y);
    vec2 t = (o - uLiftOrigin) / uLiftTexel - 0.5;
    vec2 fl = floor(t);
    vec2 f = t - fl;
    ivec2 i0 = ivec2(fl);
    vec4 top = mix(liftFetch(i0), liftFetch(i0 + ivec2(1, 0)), f.x);
    vec4 bot = mix(liftFetch(i0 + ivec2(0, 1)), liftFetch(i0 + ivec2(1, 1)), f.x);
    return mix(top, bot, f.y);
}

float veilFetch(ivec2 p) {
    ivec2 sz = textureSize(uVeilTex, 0);
    if (p.x < 0 || p.y < 0 || p.x >= sz.x || p.y >= sz.y) {
        return 0.0;
    }
    return texelFetch(uVeilTex, p, 0).r;
}

// Couverture de la sélection au pixel de toile c (centre en c + 0,5 si c est entier), 0 hors toile. Même bilinéaire
// manuelle que sampleLift : pendant une transformation, le voile suit le contenu au même repère.
float veilCoverage(vec2 c) {
    if (uVeilMode == 3) {
        c = vec2(uVeilInv.x * c.x + uVeilInv.z * c.y + uVeilInvT.x,
                 uVeilInv.y * c.x + uVeilInv.w * c.y + uVeilInvT.y);
    }
    if (uVeilMode == 1) {
        return veilFetch(ivec2(floor(c)));
    }
    vec2 t = c - 0.5;
    vec2 fl = floor(t);
    vec2 f = t - fl;
    ivec2 i0 = ivec2(fl);
    float top = mix(veilFetch(i0), veilFetch(i0 + ivec2(1, 0)), f.x);
    float bot = mix(veilFetch(i0 + ivec2(0, 1)), veilFetch(i0 + ivec2(1, 1)), f.x);
    return mix(top, bot, f.y);
}

float lineScreenDist(float dCanvas, float nx, float ny) {
    vec2 jt = vec2(uInvView2x2.x * nx + uInvView2x2.z * ny,
                   uInvView2x2.y * nx + uInvView2x2.w * ny);
    float s = length(jt);
    if (s < 1e-6) {
        return 1e6;
    }
    return abs(dCanvas) / s;
}

float computeGridCoverage(vec2 c) {
    if (uGridType == 0) {
        return 0.0;
    }
    float spacing = max(1.0, uGridSpacing);
    if (uGridType == 1) {
        vec2 g = round(c / spacing) * spacing;
        vec2 dc = c - g;
        vec2 ds = vec2(uView2x2.x * dc.x + uView2x2.y * dc.y,
                       uView2x2.z * dc.x + uView2x2.w * dc.y);
        return clamp(1.25 - length(ds), 0.0, 1.0);
    }
    if (uGridType == 2) {
        float dx = abs(c.x - round(c.x / spacing) * spacing);
        float dy = abs(c.y - round(c.y / spacing) * spacing);
        float d = min(lineScreenDist(dx, 1.0, 0.0), lineScreenDist(dy, 0.0, 1.0));
        return clamp(1.0 - d, 0.0, 1.0);
    }
    if (uGridType == 3) {
        const float kCos30 = 0.8660254037844386;
        float p1 = c.x;
        float p2 = 0.5 * c.x + kCos30 * c.y;
        float p3 = 0.5 * c.x - kCos30 * c.y;
        float d1 = lineScreenDist(p1 - round(p1 / spacing) * spacing, 1.0, 0.0);
        float d2 = lineScreenDist(p2 - round(p2 / spacing) * spacing, 0.5, kCos30);
        float d3 = lineScreenDist(p3 - round(p3 / spacing) * spacing, 0.5, -kCos30);
        float d = min(d1, min(d2, d3));
        return clamp(1.0 - d, 0.0, 1.0);
    }
    // Thirds (4)
    float dx = min(abs(c.x - uCanvasSize.x / 3.0), abs(c.x - (2.0 * uCanvasSize.x) / 3.0));
    float dy = min(abs(c.y - uCanvasSize.y / 3.0), abs(c.y - (2.0 * uCanvasSize.y) / 3.0));
    float d = min(lineScreenDist(dx, 1.0, 0.0), lineScreenDist(dy, 0.0, 1.0));
    return clamp(1.0 - d, 0.0, 1.0);
}

void main() {
    vec2 canvasPos = vUv * uCanvasSize;
    vec3 col = uPaperColor;
    if (uPaperGrain > 0.0) {
        float grain = texture(uPaperTex, canvasPos / 256.0).r;
        col = clamp(col + (grain - 0.5) * uPaperGrain, 0.0, 1.0);
    }

    if (uFinalMode != 0) {
        vec4 ab = texture(uAboveTex, vUv);
        col = ab.rgb + col * (1.0 - ab.a);
        if (uHasLift != 0) {
            vec4 lf = sampleLift(canvasPos) * uActiveOpacity;
            col = lf.rgb + col * (1.0 - lf.a);
        }
    } else {
        vec4 b = texture(uBelowTex, vUv);
        if (uActiveBlendMode == 0) {
            col = b.rgb + col * (1.0 - b.a);
        }

        vec4 act = applyWetToActive(texture(uActiveTex, vUv), wetAt(vUv), canvasPos);
        if (uMaskTarget != 0) {
            act = texture(uMaskedLayerTex, vUv) * act.r;
        }
        if (uHasLift != 0) {
            vec4 lf = sampleLift(canvasPos);
            act = lf + act * (1.0 - lf.a);
        }
        if (uActiveClipped != 0) {
            float baseA = (uHasClipBaseTex != 0) ? texture(uClipBaseTex, vUv).r : 0.0;
            act *= baseA;
        }
        act *= uActiveOpacity;
        if (uActiveBlendMode != 0) {
            // Source arrondie à 8 bits comme pour le mode final : sinon Teinte ou Densité amplifient l'écart.
            act = blendOver(floor(act * 255.0 + 0.5) / 255.0, b, uActiveBlendMode);   // sur below seul, puis le papier
        }
        col = act.rgb + col * (1.0 - act.a);

        vec4 ab = texture(uAboveTex, vUv);
        col = ab.rgb + col * (1.0 - ab.a);
    }

    if (uGridType != 0 && uGridColor.a > 0.0) {
        float gCov = computeGridCoverage(canvasPos);
        if (gCov > 0.0) {
            col = mix(col, uGridColor.rgb, uGridColor.a * gCov);
        }
    }

    if (uVeilMode != 0) {
        col *= 1.0 - uVeilAlpha * (1.0 - veilCoverage(canvasPos));
    }

    if (uGrayscale != 0) {
        float lum = dot(col, vec3(0.2126, 0.7152, 0.0722));
        col = vec3(lum);
    }
    if (uNegative != 0) {
        col = 1.0 - col;
    }

    fragColor = vec4(col, 1.0);
}
)", nullptr};

inline constexpr const char* kPresentDabsVert[] = {R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aDab; // x, y, radius, flow
layout(location = 3) in uint aTipShape;
layout(location = 2) in vec2 aShape; // angle du grand axe, aspect (petit axe / grand axe)
layout(location = 4) in vec3 aJitter; // voir kStampWetVert

uniform mat3 uView;
uniform vec2 uViewportSize;
uniform int uJitterOn;
uniform vec3 uBaseColour;
uniform vec3 uJitterAmp;

out vec2 vLocal;
out vec2 vCanvasPos;
out float vRadius;
out float vFlow;
flat out highp int vTipShape;
flat out vec3 vColour;
out vec3 vFrame; // cos(angle), sin(angle), 1 / aspect ; 0 = tampon rond
)", kGlslShiftColour, kGlslDabIndexVert, R"(
void main() {
    vTipShape = int(aTipShape);
    vColour = (uJitterOn != 0) ? shiftColour(uBaseColour, uJitterAmp, aJitter) : uBaseColour;
    float r = aDab.z;
    float flow = clamp(aDab.w, 0.0, 1.0);
    if (r <= 0.0 || flow <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        vLocal = vec2(0.0);
        vCanvasPos = vec2(0.0);
        vRadius = 0.0;
        vFlow = 0.0;
        vFrame = vec3(0.0);
#ifdef ESQ_EXTENDED
        emitDabDynamics(aShape);
#endif
        return;
    }
    float padR = ((vTipShape == 1 || vTipShape == 2) ? r * 1.414214 : r) + 0.5;
    vec2 local = (aPos * 2.0 - 1.0) * padR;
    vec2 canvasPos = aDab.xy + local;
    vec3 sp = uView * vec3(canvasPos, 1.0);
    vec2 screenPos = sp.xy / sp.z;
    vec2 ndc = vec2((screenPos.x / uViewportSize.x) * 2.0 - 1.0,
                    1.0 - (screenPos.y / uViewportSize.y) * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vLocal = local;
    vCanvasPos = canvasPos;
    vRadius = r;
    vFlow = flow;
#ifdef ESQ_EXTENDED
    emitDabDynamics(aShape);
#endif
    vFrame = (aShape.y < 1.0 || vTipShape != 0) ? vec3(cos(aShape.x), sin(aShape.x), 1.0 / max(aShape.y, 0.05)) : vec3(0.0);
}
)", nullptr};

inline constexpr const char* kPresentDabsFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform float uHardness;
uniform float uOpacity;
uniform int uClone;            // 1 : couleur prise dans la source du clonage
uniform float uGrainStrength;
uniform float uGrainLift;      // < 0 : non ; sinon gomme « mie de pain », opacité du calque (uOpacity = celle du trait)
uniform sampler2D uSelTex;     // couverture de sélection R8, pleine toile (peindre dans la sélection)
uniform int uHasSel;
uniform sampler2D uClipBaseTex;
uniform int uActiveClipped;
uniform int uHasClipBaseTex;
uniform int uGrayscale;
uniform int uNegative;
uniform vec2 uCanvasSize;      // hors de la feuille, rien n'est peint (sinon la gomme blanchissait l'espace de travail)

in vec2 vLocal;
in vec2 vCanvasPos;
in float vRadius;
in float vFlow;
flat in highp int vTipShape;
flat in vec3 vColour;
in vec3 vFrame;

out vec4 fragColor;

)", kGlslGrainLift, kGlslDabCoverage, kGlslDabDynamics, kGlslCloneFetch, R"(
void main() {
    if (vCanvasPos.x < 0.0 || vCanvasPos.y < 0.0 || vCanvasPos.x >= uCanvasSize.x || vCanvasPos.y >= uCanvasSize.y) {
        discard;
    }
    float cov = fullCoverage(vTipShape, vFrame, vRadius, uHardness, vLocal);
    if (cov <= 0.0) {
        discard;
    }
    if (uGrainStrength > 0.0) {
        float grain = texture(uPaperTex, vCanvasPos / 256.0).r;
        cov *= mix(1.0, grain, clamp(uGrainStrength, 0.0, 1.0));
    }
    if (uHasSel != 0) {
        ivec2 q = ivec2(floor(vCanvasPos));
        ivec2 sz = textureSize(uSelTex, 0);
        if (q.x < 0 || q.y < 0 || q.x >= sz.x || q.y >= sz.y) {
            discard;
        }
        cov *= texelFetch(uSelTex, q, 0).r;
    }
    if (uActiveClipped != 0) {
        cov *= (uHasClipBaseTex != 0) ? texture(uClipBaseTex, vCanvasPos / uCanvasSize).r : 0.0;
    }
    float c = clamp(cov * vFlow, 0.0, 1.0);
    float a = clamp(c * uOpacity, 0.0, 1.0);
    if (uGrainLift >= 0.0) {
        a = grainLift(a, vCanvasPos) * uGrainLift;
    }
    if (a <= 0.0) {
        discard;
    }
    vec4 col = (uClone != 0) ? cloneAt(floor(vCanvasPos) + 0.5) : vec4(vColour, 1.0);
    if (uGrayscale != 0) {
        col.rgb = vec3(dot(col.rgb, vec3(0.2126, 0.7152, 0.0722)));
    }
    if (uNegative != 0) {
        col.rgb = col.a - col.rgb;
    }
    fragColor = col * a;
}
)", nullptr};

// Fin d'un groupe Transmettre partiel (mode final de groupe) : acc' = S + (acc − S) × k, k = opacité × masque, arrondis
// à l'octet comme le rendu CPU (mul255(acc, k) + mul255(S, 255 − k)). Écrit dans la tuile courante, sans mélange GL.
inline constexpr const char* kGroupPassThroughFrag[] = {R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uAccTex;     // copie du niveau courant (coordonnées de tuile)
uniform sampler2D uSavedTex;   // S : copie du niveau avant les enfants
uniform sampler2D uMaskTex;    // masque de groupe R8 256×256
uniform int uHasMask;
uniform float uOpacity;        // opacité 8 bits normalisée

in vec2 vUv;

out vec4 fragColor;

void main() {
    float k = uOpacity;
    if (uHasMask != 0) {
        k = floor(uOpacity * 255.0 * texture(uMaskTex, vUv).r + 0.5) / 255.0;
    }
    vec4 acc = floor(texture(uAccTex, vUv) * 255.0 * k + 0.5) / 255.0;
    vec4 base = floor(texture(uSavedTex, vUv) * 255.0 * (1.0 - k) + 0.5) / 255.0;
    fragColor = clamp(acc + base, 0.0, 1.0);
}
)", nullptr};

} // namespace esquisse::gles_shaders
