// Sources MSL de MetalRenderBackend. Traduction ligne à ligne de engine/render_gles/src/GlesShaders.hpp ; les
// formules de fusion sont celles de PixelMath.hpp. Toute modification d'un côté se reporte de l'autre.
//
// Différences imposées par Metal : l'axe y des NDC est inversé pour les cibles de toile ; les passes par tuile sont
// des noyaux de calcul qui lisent une copie de la destination (au lieu d'un ping-pong dessiné).
#include <metal_stdlib>

#include "MetalShaderTypes.h"

using namespace metal;

// Même disposition que esquisse::Dab (28 octets).
struct EsqDab {
    packed_float4 posRadiusFlow;
    packed_float2 angleAspect;
    uchar tipShape;
    char colourJitter[3];
};

struct DabVarying {
    float4 position [[position]];
    float2 local;
    float2 canvasPos;
    float radius;
    float flow;
    int tipShape [[flat]];
    int useFrame [[flat]];
    int isElliptical [[flat]];
    float contourPhase [[flat]];
    float3 frame;           // cos(angle), sin(angle), 1 / aspect
    float3 colour [[flat]]; // couleur après gigue
};

struct CanvasVarying {
    float4 position [[position]];
    float2 uv;
};

struct ScreenVarying {
    float4 position [[position]];
};

constexpr sampler kSelSampler(coord::normalized, address::clamp_to_edge, filter::nearest);
constexpr sampler kPaperSampler(coord::normalized, address::repeat, filter::linear);
constexpr sampler kTipSampler(coord::normalized, address::clamp_to_edge, filter::linear);

// ---------------------------------------------------------------------------------------------
// Tampons
// ---------------------------------------------------------------------------------------------

// Même conversion que StrokeBuilder::shiftColour (TSL), y compris l'arrondi à l'octet.
static float3 shiftColour(float3 rgb, float3 amp, float3 rnd) {
    float maxC = max(rgb.r, max(rgb.g, rgb.b));
    float minC = min(rgb.r, min(rgb.g, rgb.b));
    float delta = maxC - minC;
    float l = 0.5f * (maxC + minC);
    float s = 0.0f;
    float h = 0.0f;
    if (delta > 1e-6f) {
        s = delta / (1.0f - abs(2.0f * l - 1.0f));
        if (maxC == rgb.r) {
            h = 60.0f * fmod((rgb.g - rgb.b) / delta, 6.0f);
        } else if (maxC == rgb.g) {
            h = 60.0f * ((rgb.b - rgb.r) / delta + 2.0f);
        } else {
            h = 60.0f * ((rgb.r - rgb.g) / delta + 4.0f);
        }
        if (h < 0.0f) {
            h += 360.0f;
        }
    }
    h = fmod(h + rnd.x * amp.x * 180.0f + 360.0f, 360.0f);
    s = clamp(s + rnd.y * amp.y, 0.0f, 1.0f);
    l = clamp(l + rnd.z * amp.z, 0.0f, 1.0f);
    float c = (1.0f - abs(2.0f * l - 1.0f)) * s;
    float x = c * (1.0f - abs(fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = l - 0.5f * c;
    float3 o = float3(0.0f);
    if (h < 60.0f) { o = float3(c, x, 0.0f); }
    else if (h < 120.0f) { o = float3(x, c, 0.0f); }
    else if (h < 180.0f) { o = float3(0.0f, c, x); }
    else if (h < 240.0f) { o = float3(0.0f, x, c); }
    else if (h < 300.0f) { o = float3(x, 0.0f, c); }
    else { o = float3(c, 0.0f, x); }
    return floor(clamp(o + m, 0.0f, 1.0f) * 255.0f + 0.5f) / 255.0f;
}

static float dabCoverage(float dist, float radius, float hardness) {
    if (radius <= 0.0f || dist >= radius) {
        return 0.0f;
    }
    float h = clamp(hardness, 0.0f, 1.0f);
    float innerR = radius * h;
    if (dist <= innerR) {
        return 1.0f;
    }
    float span = radius - innerR;
    if (span <= 0.0f) {
        return 1.0f;
    }
    float t = clamp((dist - innerR) / span, 0.0f, 1.0f);
    return 1.0f - (t * t * (3.0f - 2.0f * t));
}

// Mêmes profils que pixel_math::dabDistance.
static float dabDistance(float2 rel, float3 frame, int useFrame, int tipShape, float radius) {
    if (useFrame == 0 && tipShape == 0) {
        return length(rel);
    }
    float u = rel.x * frame.x + rel.y * frame.y;
    float v = (-rel.x * frame.y + rel.y * frame.x) * frame.z;
    float dist = length(float2(u, v));
    if (tipShape == 1) {
        float r = max(radius, 0.5f);
        float stripe = 0.5f + 0.5f * sin((v / r) * 20.0f);
        dist = max(abs(u), abs(v)) + stripe * r * 0.25f;
    } else if (tipShape == 2) {
        dist = max(abs(u), abs(v)) * 0.85f + dist * 0.15f;
    } else if (tipShape == 3) {
        float grain = 0.5f + 0.5f * sin(u * 1.7f) * cos(v * 2.3f);
        dist += grain * max(radius, 0.5f) * 0.30f;
    }
    return dist;
}

static float sampleBitmapTip(texture2d<float> bitmapTip, float2 local, float3 frame, float radius) {
    if (radius <= 0.0f) {
        return 0.0f;
    }
    float u = (local.x * frame.x + local.y * frame.y) / radius;
    float v = ((-local.x * frame.y + local.y * frame.x) * frame.z) / radius;
    if (u < -1.0f || u > 1.0f || v < -1.0f || v > 1.0f) {
        return 0.0f;
    }
    float2 tipSz = float2(float(bitmapTip.get_width()), float(bitmapTip.get_height()));
    float2 coord = ((float2(u, v) * 0.5f + 0.5f) * (tipSz - 1.0f) + 0.5f) / tipSz;
    return bitmapTip.sample(kTipSampler, coord).r;
}

static float computeDabCoverage(float2 local, float3 frame, int useFrame, int isElliptical,
                                int tipShape, float radius, float hardness,
                                float contourNoise, float contourPhase,
                                int dualTipShape, float dualTipScale, float dualTipStrength,
                                int bitmapTipOn, texture2d<float> bitmapTip,
                                float2 canvasPos, float dualGrain, float dualGrainScale,
                                texture2d<float> paper) {
    float dist = dabDistance(local, frame, useFrame, tipShape, radius);
    if (contourNoise > 0.0f) {
        float theta = (abs(local.x) < 1e-6f && abs(local.y) < 1e-6f) ? 0.0f : atan2(local.y, local.x);
        float n = 0.5f + 0.5f * sin(theta * 7.0f + contourPhase) * cos(theta * 13.0f - contourPhase * 1.7f);
        dist += contourNoise * radius * 0.25f * n;
    }
    float cov = dabCoverage(dist, radius, hardness);
    if (cov <= 0.0f) {
        return 0.0f;
    }
    if (bitmapTipOn != 0) {
        cov *= sampleBitmapTip(bitmapTip, local, frame, radius);
        if (cov <= 0.0f) {
            return 0.0f;
        }
    }
    if (dualTipShape >= 0 && dualTipStrength > 0.0f) {
        float dualRadius = max(0.5f, radius * dualTipScale);
        int dualUseFrame = (isElliptical != 0 || dualTipShape != 0) ? 1 : 0;
        float dualDist = dabDistance(local, frame, dualUseFrame, dualTipShape, dualRadius);
        float dualCov = dabCoverage(dualDist, dualRadius, hardness);
        if (dualGrain > 0.0f) {
            float grain = paper.sample(kPaperSampler, canvasPos / (256.0f * dualGrainScale), level(0.0f)).r;
            dualCov *= (1.0f - dualGrain) + dualGrain * grain;
        }
        cov *= (1.0f - dualTipStrength) + dualTipStrength * dualCov;
    }
    return cov;
}

// Quadrilatère du tampon en pixels de toile ; position à remplir par l'appelant.
static DabVarying makeDab(uint vid, const device EsqDab& dab) {
    DabVarying out;
    int tip = int(dab.tipShape);
    float4 prf = float4(dab.posRadiusFlow);
    float2 shape = float2(dab.angleAspect);
    float r = prf.z;
    float flow = clamp(prf.w, 0.0f, 1.0f);
    out.tipShape = tip;
    out.contourPhase = 0.0f;
    out.colour = float3(0.0f);
    if (r <= 0.0f || flow <= 0.0f) {
        out.position = float4(2.0f, 2.0f, 0.0f, 1.0f);
        out.local = float2(0.0f);
        out.canvasPos = float2(0.0f);
        out.radius = 0.0f;
        out.flow = 0.0f;
        out.useFrame = 0;
        out.isElliptical = 0;
        out.frame = float3(0.0f);
        return out;
    }
    float padR = ((tip == 1 || tip == 2) ? r * 1.414214f : r) + 0.5f;
    float2 corner = float2(float(vid & 1u), float(vid >> 1u));
    float2 local = (corner * 2.0f - 1.0f) * padR;
    out.local = local;
    out.canvasPos = prf.xy + local;
    out.radius = r;
    out.flow = flow;
    out.isElliptical = (shape.y < 1.0f) ? 1 : 0;
    out.useFrame = (shape.y < 1.0f || tip != 0) ? 1 : 0;
    out.frame = float3(cos(shape.x), sin(shape.x), (shape.y < 1.0f) ? (1.0f / max(shape.y, 0.05f)) : 1.0f);
    out.position = float4(0.0f, 0.0f, 0.0f, 1.0f);
    return out;
}

vertex DabVarying esq_stamp_wet_vs(uint vid [[vertex_id]],
                                   uint iid [[instance_id]],
                                   const device EsqDab* dabs [[buffer(0)]],
                                   constant EsqStampUniforms& u [[buffer(1)]],
                                   const device uint* dabIndices [[buffer(2)]]) {
    const device EsqDab& dab = dabs[iid];
    DabVarying out = makeDab(vid, dab);
    uint dabIdx = (u.hasDabIndices != 0) ? dabIndices[iid] : (u.dabBaseIndex + iid);
    out.contourPhase = float((u.strokeSeed16 ^ dabIdx) & 0xFFFFu) * 0.001f;
    float3 rnd = float3(float(dab.colourJitter[0]), float(dab.colourJitter[1]), float(dab.colourJitter[2])) / 127.0f;
    out.colour = (u.jitterOn != 0) ? shiftColour(u.baseColor.rgb, u.jitterAmp.xyz, rnd) : u.baseColor.rgb;
    if (out.radius > 0.0f) {
        float2 n = out.canvasPos / u.canvasSize;
        out.position = float4(n.x * 2.0f - 1.0f, 1.0f - n.y * 2.0f, 0.0f, 1.0f);
    }
    return out;
}

static float stampWetCov(DabVarying in, constant EsqStampUniforms& u,
                         texture2d<float> paper, texture2d<float> bitmapTip) {
    float cov = computeDabCoverage(in.local, in.frame, in.useFrame, in.isElliptical,
                                   in.tipShape, in.radius, u.hardness,
                                   u.contourNoise, in.contourPhase,
                                   u.dualTipShape, u.dualTipScale, u.dualTipStrength,
                                   u.bitmapTipOn, bitmapTip,
                                   in.canvasPos, u.dualGrain, u.dualGrainScale, paper);
    if (cov <= 0.0f) {
        return 0.0f;
    }
    if (u.grainStrength > 0.0f) {
        float grain = paper.sample(kPaperSampler, in.canvasPos / 256.0f).r;
        cov *= mix(1.0f, grain, clamp(u.grainStrength, 0.0f, 1.0f));
    }
    float c = clamp(cov * in.flow, 0.0f, 1.0f);
    // Sous ce seuil, la couverture du tampon s'arrondit à zéro en U16 sur le CPU.
    if (c < 0.5f / 65535.0f) {
        return 0.0f;
    }
    return c;
}

fragment float4 esq_stamp_wet_fs(DabVarying in [[stage_in]],
                                 constant EsqStampUniforms& u [[buffer(1)]],
                                 texture2d<float> paper [[texture(0)]],
                                 texture2d<float> bitmapTip [[texture(1)]]) {
    float c = stampWetCov(in, u, paper, bitmapTip);
    if (c <= 0.0f) {
        discard_fragment();
    }
    return float4(c, 0.0f, 0.0f, 1.0f);
}

struct WetJitterOut {
    float4 cov [[color(0)]];
    float4 col [[color(1)]];
};

fragment WetJitterOut esq_stamp_wet_jitter_fs(DabVarying in [[stage_in]],
                                              constant EsqStampUniforms& u [[buffer(1)]],
                                              texture2d<float> paper [[texture(0)]],
                                              texture2d<float> bitmapTip [[texture(1)]]) {
    float c = stampWetCov(in, u, paper, bitmapTip);
    if (c <= 0.0f) {
        discard_fragment();
    }
    WetJitterOut out;
    out.cov = float4(c, 0.0f, 0.0f, 1.0f);
    out.col = float4(in.colour * c, c);
    return out;
}

// ---------------------------------------------------------------------------------------------
// Trait : masque humide appliqué au calque actif
// ---------------------------------------------------------------------------------------------

// Le dessous arrive recalé sur la couleur du trait dans son bruit de quantification (cf. PixelMath.hpp).
static float3 pigmentChannels(float3 dstSrgb, float3 color, float t) {
    float3 rd = clamp(pow(dstSrgb, float3(2.2f)), float3(0.001f), float3(1.0f));
    float3 rs = clamp(pow(clamp(color, 0.0f, 1.0f), float3(2.2f)), float3(0.001f), float3(1.0f));
    float3 ksd = (1.0f - rd) * (1.0f - rd) / (2.0f * rd);
    float3 kss = (1.0f - rs) * (1.0f - rs) / (2.0f * rs);
    float3 ks = mix(ksd, kss, t);
    float3 rLin = clamp(1.0f / (1.0f + ks + sqrt(ks * ks + 2.0f * ks)), 0.0f, 1.0f);
    return pow(rLin, float3(1.0f / 2.2f));
}

// Gomme « mie de pain » (cf. pixel_math::grainLift).
static float grainLift(float a, float g) {
    float over = max(0.0f, g - clamp(1.0f - a * 1.15f, 0.0f, 1.0f) + 0.15f);
    float peaks = over * (0.5f + a) * clamp(over / 0.15f, 0.0f, 1.0f);
    return clamp(max(0.2f * a * g, peaks) * min(1.0f, a * 10.0f), 0.0f, 1.0f);
}

// Mélange pigmentaire spectral (cf. pixel_math::spectralMix), sRGB 0..1.
static float3 spectralLin(float3 x) {
    return select(x / 12.92f, pow((x + 0.055f) / 1.055f, float3(2.4f)), x > float3(0.04045f));
}
static float4 spectralUp(float3 c) {
    return float4(c.b, 0.6f * c.g + 0.4f * c.b, 0.6f * c.g + 0.4f * c.r, c.r);
}
static float3 spectralDown(float4 s) {
    return float3(s.w, 0.5f * (s.y - 0.4f * s.x) / 0.6f + 0.5f * (s.z - 0.4f * s.w) / 0.6f, s.x);
}
static float3 spectralMix(float3 a, float3 b, float t) {
    float3 la = spectralLin(clamp(a, 0.0f, 1.0f));
    float3 lb = spectralLin(clamp(b, 0.0f, 1.0f));
    float4 sa = clamp(spectralUp(la), 0.02f, 1.0f);
    float4 sb = clamp(spectralUp(lb), 0.02f, 1.0f);
    float4 ks = mix((1.0f - sa) * (1.0f - sa) / (2.0f * sa), (1.0f - sb) * (1.0f - sb) / (2.0f * sb), t);
    float4 sm = 1.0f / (1.0f + ks + sqrt(ks * ks + 2.0f * ks));
    float3 km = spectralDown(sm) + (1.0f - t) * (la - spectralDown(sa)) + t * (lb - spectralDown(sb));
    float3 v = clamp(0.3f * mix(la, lb, t) + 0.7f * km, 0.0f, 1.0f);
    return select(v * 12.92f, 1.055f * pow(v, float3(1.0f / 2.4f)) - 0.055f, v > float3(0.0031308f));
}

// Couleur d'un pigment (mode 1) ou spectrale (mode 2) sur un dessous non transparent.
static float3 pigmentMix(float3 dst, float da, float3 color, float t, int mode) {
    float snapE = 0.75f / (255.0f * da);
    float3 dstRaw = clamp(dst / da, 0.0f, 1.0f);
    float3 under = select(dstRaw, color, abs(dstRaw - color) <= float3(snapE));
    return mode == 2 ? spectralMix(under, color, t) : pigmentChannels(under, color, t);
}

static float4 applyWetToActive(float4 act, float w, constant EsqStroke& s, float3 color, float grain) {
    float wa = clamp(w * s.opacity, 0.0f, 1.0f);
    if (wa <= 0.0f) {
        return act;
    }
    if (s.erase != 0) {
        if (s.alphaLock != 0) {
            return act;
        }
        return act * (1.0f - (s.erase == 2 ? grainLift(wa, grain) : wa));
    }
    if (s.pigment != 0) {
        if (act.a <= 0.0f) {
            if (s.alphaLock != 0) {
                return act;
            }
            return float4(color * wa, wa);
        }
        float3 rSrgb = pigmentMix(act.rgb, act.a, color, wa, s.pigment);
        float outA = (s.alphaLock != 0) ? act.a : (act.a + wa * (1.0f - act.a));
        return float4(rSrgb * outA, outA);
    }
    float3 srgb = color * wa;
    if (s.alphaLock != 0) {
        if (act.a <= 0.0f) {
            return act;
        }
        return float4(srgb * act.a + act.rgb * (1.0f - wa), act.a);
    }
    return float4(srgb, wa) + act * (1.0f - wa);
}

// Masque humide limité à la sélection (peindre dans la sélection), au pixel de toile p.
static float wetAt(texture2d<float, access::read> wet, texture2d<float, access::read> sel, int hasSel, uint2 p) {
    float w = wet.read(p).r;
    if (hasSel != 0) {
        w *= sel.read(p).r;
    }
    return w;
}

static float4 sampleCloneTex(texture2d<float, access::read> cloneTex, int hasCloneTex,
                             int2 canvasSize, int tileableMode, float2 pos) {
    if (hasCloneTex == 0) {
        return float4(0.0f);
    }
    int2 sp = int2(floor(pos));
    bool wrapX = (tileableMode == 1 || tileableMode == 2);
    bool wrapY = (tileableMode == 1 || tileableMode == 3);
    if (wrapX) {
        sp.x = ((sp.x % canvasSize.x) + canvasSize.x) % canvasSize.x;
    }
    if (wrapY) {
        sp.y = ((sp.y % canvasSize.y) + canvasSize.y) % canvasSize.y;
    }
    if (sp.x < 0 || sp.y < 0 || sp.x >= canvasSize.x || sp.y >= canvasSize.y) {
        return float4(0.0f);
    }
    return cloneTex.read(uint2(sp));
}

// Trait en cours au pixel de toile p : même choix de source que la fusion (esq_commit_wet, esq_commit_pigment).
static float4 applyStrokeToActive(float4 act, float w, uint2 p, int2 canvasSize,
                                  constant EsqStroke& s, constant EsqLive& live,
                                  texture2d<float, access::read> wetCol,
                                  texture2d<float, access::read> cloneTex, float grain) {
    if (live.useClone != 0) {
        float a = clamp(w * s.opacity, 0.0f, 1.0f);
        if (a <= 0.0f) {
            return act;
        }
        float4 sr = a * sampleCloneTex(cloneTex, 1, canvasSize, live.tileableMode,
                                       float2(p) + 0.5f + live.cloneOffset);
        if (s.alphaLock != 0) {
            return (act.a <= 0.0f) ? act : float4(sr.rgb * act.a + act.rgb * (1.0f - sr.a), act.a);
        }
        return sr + act * (1.0f - sr.a);
    }
    float3 color = s.color.rgb;
    if (live.useWetCol != 0) {
        float4 wc = wetCol.read(p);
        if (wc.a > 1e-6f) {
            color = clamp(wc.rgb / wc.a, 0.0f, 1.0f);
        }
    }
    return applyWetToActive(act, w, s, color, grain);
}

// Fusion normale, gomme et clonage : mêmes résultats que le rendu CPU de référence.
kernel void esq_commit_wet(texture2d<float, access::read> dstCopy [[texture(0)]],
                           texture2d<float, access::read> wet [[texture(1)]],
                           texture2d<float, access::read> sel [[texture(2)]],
                           texture2d<float, access::write> active [[texture(3)]],
                           texture2d<float, access::read> wetCol [[texture(4)]],
                           texture2d<float, access::read> cloneTex [[texture(5)]],
                           texture2d<float, access::read> paper [[texture(6)]],
                           constant EsqCommitUniforms& u [[buffer(0)]],
                           uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    uint2 p = uint2(u.origin) + gid;
    float w = wetAt(wet, sel, u.hasSel, p);
    float a = clamp(w * u.stroke.opacity, 0.0f, 1.0f);
    if (a <= 0.0f) {
        return;
    }
    float4 d = dstCopy.read(gid);
    float4 result;
    if (u.stroke.erase != 0) {
        if (u.stroke.alphaLock != 0) {
            return;
        }
        result = d * (1.0f - (u.stroke.erase == 2 ? grainLift(a, paper.read(p & 255u).r) : a));
    } else if (u.useClone != 0) {
        float4 src = sampleCloneTex(cloneTex, u.hasCloneTex, u.canvasSize, u.tileableMode,
                                    float2(p) + 0.5f + u.cloneOffset);
        float4 sr = src * a;
        if (u.stroke.alphaLock != 0) {
            if (d.a <= 0.0f) {
                return;
            }
            result = float4(sr.rgb * d.a + d.rgb * (1.0f - sr.a), d.a);
        } else {
            result = sr + d * (1.0f - sr.a);
        }
    } else {
        float3 color = u.stroke.color.rgb;
        if (u.hasWetCol != 0) {
            float4 wc = wetCol.read(p);
            if (wc.a > 1e-6f) {
                color = clamp(wc.rgb / wc.a, 0.0f, 1.0f);
            }
        }
        if (u.stroke.alphaLock != 0) {
            result = float4(color * a * d.a + d.rgb * (1.0f - a), d.a);
        } else {
            result = float4(color * a, a) + d * (1.0f - a);
        }
    }
    active.write(result, p);
}

kernel void esq_commit_pigment(texture2d<float, access::read> dstCopy [[texture(0)]],
                               texture2d<float, access::read> wet [[texture(1)]],
                               texture2d<float, access::read> sel [[texture(2)]],
                               texture2d<float, access::write> active [[texture(3)]],
                               texture2d<float, access::read> wetCol [[texture(4)]],
                               constant EsqCommitUniforms& u [[buffer(0)]],
                               uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    uint2 p = uint2(u.origin) + gid;
    float w = wetAt(wet, sel, u.hasSel, p);
    float t = clamp(w * u.stroke.opacity, 0.0f, 1.0f);
    if (t <= 0.0f) {
        return;
    }
    float4 d = dstCopy.read(gid);
    float3 color = u.stroke.color.rgb;
    if (u.hasWetCol != 0) {
        float4 wc = wetCol.read(p);
        if (wc.a > 1e-6f) {
            color = clamp(wc.rgb / wc.a, 0.0f, 1.0f);
        }
    }
    if (d.a <= 0.0f) {
        if (u.stroke.alphaLock != 0) {
            return;
        }
        active.write(float4(color * t, t), p);
        return;
    }
    float3 rSrgb = pigmentMix(d.rgb, d.a, color, t, u.stroke.pigment);
    float outA = (u.stroke.alphaLock != 0) ? d.a : (d.a + t * (1.0f - d.a));
    active.write(float4(rSrgb * outA, outA), p);
}

kernel void esq_stamp_clone(texture2d<float, access::read> dstCopy [[texture(0)]],
                            texture2d<float, access::read> cloneTex [[texture(1)]],
                            texture2d<float, access::read> sel [[texture(2)]],
                            texture2d<float, access::write> active [[texture(3)]],
                            texture2d<float> bitmapTip [[texture(4)]],
                            texture2d<float> paper [[texture(5)]],
                            constant EsqCloneUniforms& u [[buffer(0)]],
                            uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    int2 p = u.dstOrigin + int2(gid);
    float2 local = (float2(p) + 0.5f) - u.dabCenter;
    float contourPhase = float((u.strokeSeed16 ^ u.dabIndex) & 0xFFFFu) * 0.001f;
    float cov = computeDabCoverage(local, u.frame.xyz, (u.frame.w > 0.0f) ? 1 : 0, u.isElliptical,
                                   u.tipShape, u.radius, u.hardness,
                                   u.contourNoise, contourPhase,
                                   u.dualTipShape, u.dualTipScale, u.dualTipStrength,
                                   u.bitmapTipOn, bitmapTip,
                                   float2(p) + 0.5f, u.dualGrain, u.dualGrainScale, paper);
    if (cov <= 0.0f) {
        return;
    }
    float w = clamp(cov * u.flow, 0.0f, 1.0f);
    if (u.hasSel != 0) {
        w *= sel.read(uint2(p)).r;
    }
    float k = clamp(w * u.opacity, 0.0f, 1.0f);
    if (k <= 0.0f) {
        return;
    }
    float4 d = dstCopy.read(gid);
    float4 src = sampleCloneTex(cloneTex, u.hasCloneTex, u.canvasSize, u.tileableMode,
                                float2(p) + 0.5f + u.cloneOffset);
    float4 sr = src * k;
    float4 result;
    if (u.alphaLock != 0) {
        if (d.a <= 0.0f) {
            return;
        }
        result = float4(sr.rgb * d.a + d.rgb * (1.0f - sr.a), d.a);
    } else {
        result = sr + d * (1.0f - sr.a);
    }
    active.write(result, uint2(p));
}

// ---------------------------------------------------------------------------------------------
// Composites : modes de fusion 0 à 16 (BlendMode)
// ---------------------------------------------------------------------------------------------

// Fonctions W3C Compositing Level 1 (couleurs non prémultipliées) : mêmes formules que PixelMath.hpp.
static float blendLum(float3 c) {
    return dot(c, float3(0.299f, 0.587f, 0.114f));
}

static float3 blendClipColor(float3 c) {
    float l = blendLum(c);
    float n = min(min(c.r, c.g), c.b);
    float x = max(max(c.r, c.g), c.b);
    if (n < 0.0f && l > n) {
        c = l + (c - l) * (l / (l - n));
    }
    if (x > 1.0f && x > l) {
        c = l + (c - l) * ((1.0f - l) / (x - l));
    }
    return c;
}

static float3 blendSetLum(float3 c, float l) {
    return blendClipColor(c + (l - blendLum(c)));
}

static float blendSat(float3 c) {
    return max(max(c.r, c.g), c.b) - min(min(c.r, c.g), c.b);
}

static float3 blendSetSat(float3 c, float s) {
    float mn = min(min(c.r, c.g), c.b);
    float mx = max(max(c.r, c.g), c.b);
    if (mx > mn) {
        return (c - mn) * (s / (mx - mn));
    }
    return float3(0.0f);
}

// B(Cb, Cs) des modes 6 à 16 (Addition exclue : elle s'ajoute en prémultiplié, voir esq_composite).
static float3 blendFunc(int mode, float3 cb, float3 cs) {
    if (mode == 6) {                       // Densité couleur - (ColorDodge)
        float3 b = min(float3(1.0f), cb / max(float3(1.0f) - cs, float3(1e-6f)));
        b = select(b, float3(1.0f), cs >= float3(1.0f));
        return select(b, float3(0.0f), cb <= float3(0.0f));
    } else if (mode == 8) {                // Lumière douce
        float3 d = select(sqrt(cb), ((16.0f * cb - 12.0f) * cb + 4.0f) * cb, cb <= float3(0.25f));
        float3 lo = cb - (1.0f - 2.0f * cs) * cb * (1.0f - cb);
        float3 hi = cb + (2.0f * cs - 1.0f) * (d - cb);
        return select(hi, lo, cs <= float3(0.5f));
    } else if (mode == 9) {                // Teinte
        return blendSetLum(blendSetSat(cs, blendSat(cb)), blendLum(cb));
    } else if (mode == 10) {               // Couleur
        return blendSetLum(cs, blendLum(cb));
    } else if (mode == 11) {               // Densité couleur + (ColorBurn)
        float3 b = float3(1.0f) - min(float3(1.0f), (float3(1.0f) - cb) / max(cs, float3(1e-6f)));
        b = select(b, float3(0.0f), cs <= float3(0.0f));
        return select(b, float3(1.0f), cb >= float3(0.9999f));
    } else if (mode == 12) {               // Lumière crue (HardLight)
        float3 lo = cb * 2.0f * cs;
        float3 s2 = 2.0f * cs - 1.0f;
        float3 hi = cb + s2 - cb * s2;
        return select(hi, lo, cs <= float3(0.5f));
    } else if (mode == 13) {               // Différence
        return abs(cb - cs);
    } else if (mode == 14) {               // Exclusion
        return cb + cs - 2.0f * cb * cs;
    } else if (mode == 15) {               // Saturation
        return blendSetLum(blendSetSat(cb, blendSat(cs)), blendLum(cb));
    }
    return blendSetLum(cb, blendLum(cs));  // 16 : Luminosité
}

static float4 compositePixel(float4 s, float4 d, int mode) {
    float3 rgb;
    if (mode == 0) {                       // Normal
        rgb = s.rgb + d.rgb * (1.0f - s.a);
    } else if (mode == 1) {                // Produit
        rgb = s.rgb * d.rgb + s.rgb * (1.0f - d.a) + d.rgb * (1.0f - s.a);
    } else if (mode == 2) {                // Superposition (Screen)
        rgb = s.rgb + d.rgb - s.rgb * d.rgb;
    } else if (mode == 3) {                // Incrustation
        float3 lo = 2.0f * s.rgb * d.rgb;
        float3 hi = float3(s.a * d.a) - 2.0f * (float3(d.a) - d.rgb) * (float3(s.a) - s.rgb);
        float3 b = select(hi, lo, (2.0f * d.rgb) <= float3(d.a));
        rgb = b + s.rgb * (1.0f - d.a) + d.rgb * (1.0f - s.a);
    } else if (mode == 4) {                // Assombrir
        rgb = min(d.rgb * s.a, s.rgb * d.a) + s.rgb * (1.0f - d.a) + d.rgb * (1.0f - s.a);
    } else if (mode == 5) {                // Éclaircir
        rgb = max(d.rgb * s.a, s.rgb * d.a) + s.rgb * (1.0f - d.a) + d.rgb * (1.0f - s.a);
    } else if (mode == 7) {                // Addition
        rgb = s.rgb + d.rgb;
    } else {
        // co = as (1 - ab) Cs + ab (1 - as) Cb + as ab B(Cb, Cs), couleurs dé-prémultipliées.
        float3 cb = (d.a > 0.0f) ? clamp(d.rgb / d.a, 0.0f, 1.0f) : float3(0.0f);
        float3 cs = (s.a > 0.0f) ? clamp(s.rgb / s.a, 0.0f, 1.0f) : float3(0.0f);
        rgb = s.a * d.a * blendFunc(mode, cb, cs) + s.rgb * (1.0f - d.a) + d.rgb * (1.0f - s.a);
    }
    float a = s.a + d.a - s.a * d.a;
    return float4(clamp(rgb, 0.0f, 1.0f), clamp(a, 0.0f, 1.0f));
}

kernel void esq_composite(texture2d<float, access::read> src [[texture(0)]],
                          texture2d<float, access::read> dstIn [[texture(1)]],
                          texture2d<float, access::read> clipBase [[texture(2)]],
                          texture2d<float, access::write> dstOut [[texture(3)]],
                          texture2d<float, access::read> maskTex [[texture(4)]],
                          constant EsqBlendUniforms& u [[buffer(0)]],
                          uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    float4 s = src.read(gid);
    if (u.hasMask != 0) {
        // Masque d'abord, arrondi à l'octet comme mul255 du rendu CPU.
        s = floor(s * 255.0f * maskTex.read(gid).r + 0.5f) / 255.0f;
    }
    if (u.hasClip != 0) {
        s = floor(s * 255.0f * clipBase.read(gid).r + 0.5f) / 255.0f;
    }
    // Le CPU quantifie la source avant de calculer la teinte ou la densité.
    s = floor(s * 255.0f * u.opacity + 0.5f) / 255.0f;
    float4 d = dstIn.read(uint2(u.readOrigin) + gid);
    dstOut.write(compositePixel(s, d, u.blendMode), uint2(u.writeOrigin) + gid);
}

// Fin d'un groupe Transmettre partiel (mode final de groupe) : acc' = S + (acc − S) × k, k = opacité × masque, arrondis à
// l'octet comme le rendu CPU (mul255(acc, k) + mul255(S, 255 − k)). acc est une copie du niveau courant (tuile 256×256).
kernel void esq_group_passthrough(texture2d<float, access::read> acc [[texture(0)]],
                                  texture2d<float, access::read> saved [[texture(1)]],
                                  texture2d<float, access::read> maskTex [[texture(2)]],
                                  texture2d<float, access::write> dstOut [[texture(3)]],
                                  constant EsqPassUniforms& u [[buffer(0)]],
                                  uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    float k = u.opacity;
    if (u.hasMask != 0) {
        k = floor(u.opacity * 255.0f * maskTex.read(gid).r + 0.5f) / 255.0f;
    }
    float4 a = floor(acc.read(gid) * 255.0f * k + 0.5f) / 255.0f;
    float4 b = floor(saved.read(gid) * 255.0f * (1.0f - k) + 0.5f) / 255.0f;
    dstOut.write(clamp(a + b, 0.0f, 1.0f), gid);
}

// Mode final : below + active (+ wet, écrêtage, opacité) d'une tuile.
kernel void esq_final_begin(texture2d<float, access::read> below [[texture(0)]],
                            texture2d<float, access::read> active [[texture(1)]],
                            texture2d<float, access::read> wet [[texture(2)]],
                            texture2d<float, access::read> sel [[texture(3)]],
                            texture2d<float, access::read> clipBase [[texture(4)]],
                            texture2d<float, access::write> dstOut [[texture(5)]],
                            texture2d<float, access::read> maskedLayer [[texture(6)]],
                            texture2d<float, access::read> wetCol [[texture(7)]],
                            texture2d<float, access::read> cloneTex [[texture(8)]],
                            texture2d<float, access::read> paper [[texture(9)]],
                            constant EsqFinalUniforms& u [[buffer(0)]],
                            constant EsqLive& live [[buffer(1)]],
                            uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    uint2 p = uint2(u.origin) + gid;
    if (u.stage == 3) {
        dstOut.write(float4(0.0f), gid);
        return;
    }
    if (u.stage == 1) {
        dstOut.write(below.read(p), gid);
        return;
    }
    float4 col = (u.stage == 2) ? float4(0.0f) : below.read(p);
    float4 act = applyStrokeToActive(active.read(p), wetAt(wet, sel, u.hasSel, p), p,
                                     int2(active.get_width(), active.get_height()), u.stroke, live,
                                     wetCol, cloneTex, paper.read(p & 255u).r);
    if (u.maskTarget != 0) {
        act = maskedLayer.read(p) * act.r;
    }
    if (u.activeClipped != 0) {
        float baseA = (u.hasClipBase != 0) ? clipBase.read(p).r : 0.0f;
        act *= baseA;
    }
    act *= u.activeOpacity;
    dstOut.write(act + col * (1.0f - act.a), gid);
}

// ---------------------------------------------------------------------------------------------
// Brosses à mélange (estompe)
// ---------------------------------------------------------------------------------------------

static float4 sampleSrcPixel(texture2d<float, access::read> src, int2 c, constant EsqDirectUniforms& u) {
    if (c.x < 0 || c.y < 0 || c.x >= u.canvasSize.x || c.y >= u.canvasSize.y) {
        return float4(0.0f);
    }
    int2 loc = c - int2(u.srcOrigin);
    if (loc.x < 0 || loc.y < 0 || loc.x >= u.srcSize.x || loc.y >= u.srcSize.y) {
        return float4(0.0f);
    }
    return src.read(uint2(loc));
}

kernel void esq_stamp_direct(texture2d<float, access::read> dstCopy [[texture(0)]],
                             texture2d<float, access::read> srcCopy [[texture(1)]],
                             texture2d<float, access::read> sel [[texture(2)]],
                             texture2d<float, access::write> active [[texture(3)]],
                             constant EsqDirectUniforms& u [[buffer(0)]],
                             uint2 gid [[thread_position_in_grid]]) {
    if (int(gid.x) >= u.size.x || int(gid.y) >= u.size.y) {
        return;
    }
    int2 p = int2(u.dstOrigin) + int2(gid);
    float4 dst = dstCopy.read(gid);
    float2 rel = (float2(p) + 0.5f) - u.dabCenter;
    float dist = dabDistance(rel, u.frame.xyz, (u.frame.z > 0.0f) ? 1 : 0, u.tipShape, u.radius);
    float cov = dabCoverage(dist, u.radius, u.hardness);
    float k = clamp(cov * u.flow * u.strength, 0.0f, 1.0f);
    if (u.hasSel != 0) {
        k *= sel.read(uint2(p)).r;
    }
    if (k <= 0.0f) {
        return;
    }
    float2 f = float2(p) - u.delta;
    int2 i0 = int2(floor(f));
    float2 frac = f - float2(i0);
    float4 s00 = sampleSrcPixel(srcCopy, i0, u);
    float4 s10 = sampleSrcPixel(srcCopy, i0 + int2(1, 0), u);
    float4 s01 = sampleSrcPixel(srcCopy, i0 + int2(0, 1), u);
    float4 s11 = sampleSrcPixel(srcCopy, i0 + int2(1, 1), u);
    float4 srcVal = mix(mix(s00, s10, frac.x), mix(s01, s11, frac.x), frac.y);
    active.write(mix(dst, srcVal, k), uint2(p));
}

// ---------------------------------------------------------------------------------------------
// Affichage
// ---------------------------------------------------------------------------------------------

// Triangle couvrant toute la cible (découpé par le ciseau).
vertex ScreenVarying esq_fullscreen_vs(uint vid [[vertex_id]]) {
    ScreenVarying out;
    float2 p = float2(float((vid << 1u) & 2u), float(vid & 2u));
    out.position = float4(p * 2.0f - 1.0f, 0.0f, 1.0f);
    return out;
}

fragment float4 esq_fill_fs(constant float4& color [[buffer(0)]]) {
    return color;
}

// Copie de la surface composée vers le drawable (mêmes dimensions).
fragment float4 esq_blit_fs(ScreenVarying in [[stage_in]], texture2d<float, access::read> surface [[texture(0)]]) {
    uint2 size = uint2(surface.get_width(), surface.get_height());
    return surface.read(min(uint2(in.position.xy), size - 1u));
}

static float4 canvasToClip(float2 canvasPos, constant EsqViewUniforms& v) {
    float3 sp = v.view * float3(canvasPos, 1.0f);
    float2 screenPos = sp.xy / sp.z;
    return float4((screenPos.x / v.viewportSize.x) * 2.0f - 1.0f,
                  1.0f - (screenPos.y / v.viewportSize.y) * 2.0f, 0.0f, 1.0f);
}

vertex CanvasVarying esq_present_canvas_vs(uint vid [[vertex_id]], constant EsqViewUniforms& v [[buffer(0)]]) {
    CanvasVarying out;
    float2 corner = float2(float(vid & 1u), float(vid >> 1u));
    out.position = canvasToClip(corner * v.canvasSize, v);
    out.uv = corner;
    return out;
}

static float4 liftFetch(texture2d<float, access::read> lift, int2 p, constant EsqPresentUniforms& u) {
    if (p.x < 0 || p.y < 0 || p.x >= int(u.liftTexSize.x) || p.y >= int(u.liftTexSize.y)) {
        return float4(0.0f);
    }
    return lift.read(uint2(p));
}

// Bilinéaire manuelle (texels hors texture = transparents), identique au rendu CPU de référence.
static float4 sampleLift(texture2d<float, access::read> lift, float2 c, constant EsqPresentUniforms& u) {
    float2 o = float2(u.liftInv.x * c.x + u.liftInv.z * c.y + u.liftInvT.x,
                      u.liftInv.y * c.x + u.liftInv.w * c.y + u.liftInvT.y);
    float2 t = (o - u.liftOrigin) / u.liftTexel - 0.5f;
    float2 fl = floor(t);
    float2 f = t - fl;
    int2 i0 = int2(fl);
    float4 top = mix(liftFetch(lift, i0, u), liftFetch(lift, i0 + int2(1, 0), u), f.x);
    float4 bot = mix(liftFetch(lift, i0 + int2(0, 1), u), liftFetch(lift, i0 + int2(1, 1), u), f.x);
    return mix(top, bot, f.y);
}

static float veilFetch(texture2d<float, access::read> veil, int2 p) {
    if (p.x < 0 || p.y < 0 || p.x >= int(veil.get_width()) || p.y >= int(veil.get_height())) {
        return 0.0f;
    }
    return veil.read(uint2(p)).r;
}

// Couverture de la sélection au pixel de toile c, 0 hors toile. Modes : 1 au plus proche, 2 bilinéaire,
// 3 bilinéaire après M⁻¹ (le voile suit le contenu transformé).
static float veilCoverage(texture2d<float, access::read> veil, float2 c, constant EsqPresentUniforms& u) {
    if (u.veilMode == 3) {
        c = float2(u.veilInv.x * c.x + u.veilInv.z * c.y + u.veilInvT.x,
                   u.veilInv.y * c.x + u.veilInv.w * c.y + u.veilInvT.y);
    }
    if (u.veilMode == 1) {
        return veilFetch(veil, int2(floor(c)));
    }
    float2 t = c - 0.5f;
    float2 fl = floor(t);
    float2 f = t - fl;
    int2 i0 = int2(fl);
    float top = mix(veilFetch(veil, i0), veilFetch(veil, i0 + int2(1, 0)), f.x);
    float bot = mix(veilFetch(veil, i0 + int2(0, 1)), veilFetch(veil, i0 + int2(1, 1)), f.x);
    return mix(top, bot, f.y);
}

static float lineScreenDist(float dCanvas, float nx, float ny, constant EsqPresentUniforms& u) {
    float2 jt = float2(u.invView2x2.x * nx + u.invView2x2.z * ny,
                       u.invView2x2.y * nx + u.invView2x2.w * ny);
    float s = length(jt);
    if (s < 1e-6f) {
        return 1e6f;
    }
    return abs(dCanvas) / s;
}

static float computeGridCoverage(float2 c, constant EsqPresentUniforms& u) {
    if (u.gridType == 0) {
        return 0.0f;
    }
    float spacing = max(1.0f, u.gridSpacing);
    if (u.gridType == 1) {                 // points
        float2 g = round(c / spacing) * spacing;
        float2 dc = c - g;
        float2 ds = float2(u.view2x2.x * dc.x + u.view2x2.y * dc.y,
                           u.view2x2.z * dc.x + u.view2x2.w * dc.y);
        return clamp(1.25f - length(ds), 0.0f, 1.0f);
    }
    if (u.gridType == 2) {                 // carreaux
        float dx = abs(c.x - round(c.x / spacing) * spacing);
        float dy = abs(c.y - round(c.y / spacing) * spacing);
        float d = min(lineScreenDist(dx, 1.0f, 0.0f, u), lineScreenDist(dy, 0.0f, 1.0f, u));
        return clamp(1.0f - d, 0.0f, 1.0f);
    }
    if (u.gridType == 3) {                 // isométrique
        const float kCos30 = 0.8660254037844386f;
        float p1 = c.x;
        float p2 = 0.5f * c.x + kCos30 * c.y;
        float p3 = 0.5f * c.x - kCos30 * c.y;
        float d1 = lineScreenDist(p1 - round(p1 / spacing) * spacing, 1.0f, 0.0f, u);
        float d2 = lineScreenDist(p2 - round(p2 / spacing) * spacing, 0.5f, kCos30, u);
        float d3 = lineScreenDist(p3 - round(p3 / spacing) * spacing, 0.5f, -kCos30, u);
        float d = min(d1, min(d2, d3));
        return clamp(1.0f - d, 0.0f, 1.0f);
    }
    // Tiers (4)
    float dx = min(abs(c.x - u.canvasSize.x / 3.0f), abs(c.x - (2.0f * u.canvasSize.x) / 3.0f));
    float dy = min(abs(c.y - u.canvasSize.y / 3.0f), abs(c.y - (2.0f * u.canvasSize.y) / 3.0f));
    float d = min(lineScreenDist(dx, 1.0f, 0.0f, u), lineScreenDist(dy, 0.0f, 1.0f, u));
    return clamp(1.0f - d, 0.0f, 1.0f);
}

fragment float4 esq_present_canvas_fs(CanvasVarying in [[stage_in]],
                                      constant EsqPresentUniforms& u [[buffer(0)]],
                                      sampler canvasSampler [[sampler(0)]],
                                      texture2d<float> below [[texture(0)]],
                                      texture2d<float> active [[texture(1)]],
                                      texture2d<float> wet [[texture(2)]],
                                      texture2d<float> above [[texture(3)]],
                                      texture2d<float> paper [[texture(4)]],
                                      texture2d<float> clipBase [[texture(5)]],
                                      texture2d<float, access::read> lift [[texture(6)]],
                                      texture2d<float> sel [[texture(7)]],
                                      texture2d<float, access::read> veil [[texture(8)]],
                                      texture2d<float> maskedLayer [[texture(9)]],
                                      texture2d<float, access::read> wetCol [[texture(10)]],
                                      texture2d<float, access::read> cloneTex [[texture(11)]],
                                      constant EsqLive& live [[buffer(1)]]) {
    float2 canvasPos = in.uv * u.canvasSize;
    float3 col = u.paperColor.rgb;
    if (u.paperGrain > 0.0f) {
        float grain = paper.sample(kPaperSampler, canvasPos / 256.0f).r;
        col = clamp(col + (grain - 0.5f) * u.paperGrain, 0.0f, 1.0f);
    }

    if (u.finalMode != 0) {
        float4 ab = above.sample(canvasSampler, in.uv);
        col = ab.rgb + col * (1.0f - ab.a);
        if (u.hasLift != 0) {
            float4 lf = sampleLift(lift, canvasPos, u) * u.activeOpacity;
            col = lf.rgb + col * (1.0f - lf.a);
        }
    } else {
        float4 b = below.sample(canvasSampler, in.uv);
        if (u.activeBlendMode == 0) {
            col = b.rgb + col * (1.0f - b.a);
        }

        float w = wet.sample(canvasSampler, in.uv).r;
        if (u.hasSel != 0) {
            w *= sel.sample(kSelSampler, in.uv).r;
        }
        int2 canvasSize = int2(u.canvasSize);
        uint2 p = uint2(clamp(int2(floor(canvasPos)), int2(0), canvasSize - 1));
        float4 act = applyStrokeToActive(active.sample(canvasSampler, in.uv), w, p, canvasSize, u.stroke, live,
                                         wetCol, cloneTex,
                                         paper.sample(kPaperSampler, (floor(canvasPos) + 0.5f) / 256.0f).r);
        if (u.maskTarget != 0) {
            act = maskedLayer.sample(canvasSampler, in.uv) * act.r;
        }
        if (u.hasLift != 0) {
            float4 lf = sampleLift(lift, canvasPos, u);
            act = lf + act * (1.0f - lf.a);
        }
        if (u.activeClipped != 0) {
            float baseA = (u.hasClipBase != 0) ? clipBase.sample(canvasSampler, in.uv).r : 0.0f;
            act *= baseA;
        }
        act *= u.activeOpacity;
        if (u.activeBlendMode != 0) {
            act = compositePixel(floor(act * 255.0f + 0.5f) / 255.0f, b, u.activeBlendMode);   // sur below, puis le papier
        }
        col = act.rgb + col * (1.0f - act.a);

        float4 ab = above.sample(canvasSampler, in.uv);
        col = ab.rgb + col * (1.0f - ab.a);
    }

    if (u.gridType != 0 && u.gridColor.a > 0.0f) {
        float gCov = computeGridCoverage(canvasPos, u);
        if (gCov > 0.0f) {
            col = mix(col, u.gridColor.rgb, u.gridColor.a * gCov);
        }
    }

    if (u.veilMode != 0) {
        col *= 1.0f - u.veilAlpha * (1.0f - veilCoverage(veil, canvasPos, u));
    }

    if (u.grayscale != 0) {
        col = float3(dot(col, float3(0.2126f, 0.7152f, 0.0722f)));
    }
    if (u.negative != 0) {
        col = 1.0f - col;
    }

    return float4(col, 1.0f);
}

vertex DabVarying esq_present_dabs_vs(uint vid [[vertex_id]],
                                      uint iid [[instance_id]],
                                      const device EsqDab* dabs [[buffer(0)]],
                                      constant EsqViewUniforms& v [[buffer(1)]]) {
    DabVarying out = makeDab(vid, dabs[iid]);
    if (out.radius > 0.0f) {
        out.position = canvasToClip(out.canvasPos, v);
    }
    return out;
}

fragment float4 esq_present_dabs_fs(DabVarying in [[stage_in]],
                                    constant EsqDabUniforms& u [[buffer(0)]],
                                    sampler canvasSampler [[sampler(0)]],
                                    texture2d<float> paper [[texture(0)]],
                                    texture2d<float> clipBase [[texture(1)]],
                                    texture2d<float, access::read> sel [[texture(2)]],
                                    texture2d<float> bitmapTip [[texture(3)]]) {
    // Hors de la feuille, rien n'est peint (sinon la gomme blanchirait l'espace de travail).
    if (in.canvasPos.x < 0.0f || in.canvasPos.y < 0.0f ||
        in.canvasPos.x >= u.canvasSize.x || in.canvasPos.y >= u.canvasSize.y) {
        discard_fragment();
    }
    float phase = float(u.strokeSeed16 & 0xFFFFu) * 0.001f;
    float cov = computeDabCoverage(in.local, in.frame, in.useFrame, in.isElliptical,
                                   in.tipShape, in.radius, u.hardness,
                                   u.contourNoise, phase,
                                   u.dualTipShape, u.dualTipScale, u.dualTipStrength,
                                   u.bitmapTipOn, bitmapTip,
                                   in.canvasPos, u.dualGrain, u.dualGrainScale, paper);
    if (cov <= 0.0f) {
        discard_fragment();
    }
    if (u.grainStrength > 0.0f) {
        float grain = paper.sample(kPaperSampler, in.canvasPos / 256.0f).r;
        cov *= mix(1.0f, grain, clamp(u.grainStrength, 0.0f, 1.0f));
    }
    if (u.hasSel != 0) {
        int2 q = int2(floor(in.canvasPos));
        if (q.x < 0 || q.y < 0 || q.x >= int(sel.get_width()) || q.y >= int(sel.get_height())) {
            discard_fragment();
        } else {
            cov *= sel.read(uint2(q)).r;
        }
    }
    if (u.activeClipped != 0) {
        cov *= (u.hasClipBase != 0) ? clipBase.sample(canvasSampler, in.canvasPos / u.canvasSize).r : 0.0f;
    }
    float c = clamp(cov * in.flow, 0.0f, 1.0f);
    float a = clamp(c * u.opacity, 0.0f, 1.0f);
    if (u.grainLift >= 0.0f) {
        a = grainLift(a, paper.sample(kPaperSampler, (floor(in.canvasPos) + 0.5f) / 256.0f).r) * u.grainLift;
    }
    if (a <= 0.0f) {
        discard_fragment();
    }
    float3 col = u.color.rgb;
    if (u.grayscale != 0) {
        col = float3(dot(col, float3(0.2126f, 0.7152f, 0.0722f)));
    }
    if (u.negative != 0) {
        col = 1.0f - col;
    }
    return float4(col * a, a);
}
