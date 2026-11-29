#pragma once
// Sources GLSL ES 3.00 pour GlesRenderBackend.

namespace esquisse::gles_shaders {

inline constexpr const char* kStampWetVert = R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aDab; // x, y, radius, flow

uniform vec2 uCanvasSize;

out vec2 vLocal;
out vec2 vCanvasPos;
out float vRadius;
out float vFlow;

void main() {
    float r = aDab.z;
    float flow = clamp(aDab.w, 0.0, 1.0);
    if (r <= 0.0 || flow <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        vLocal = vec2(0.0);
        vCanvasPos = vec2(0.0);
        vRadius = 0.0;
        vFlow = 0.0;
        return;
    }
    float padR = r + 0.5;
    vec2 local = (aPos * 2.0 - 1.0) * padR;
    vec2 pos = aDab.xy + local;
    vec2 ndc = (pos / uCanvasSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vLocal = local;
    vCanvasPos = pos;
    vRadius = r;
    vFlow = flow;
}
)";

inline constexpr const char* kStampWetFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform float uHardness;
uniform float uGrainStrength;
uniform sampler2D uPaperTex;

in vec2 vLocal;
in vec2 vCanvasPos;
in float vRadius;
in float vFlow;

out vec4 fragColor;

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

void main() {
    float dist = length(vLocal);
    float cov = dabCoverage(dist, vRadius, uHardness);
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
    fragColor = vec4(c, 0.0, 0.0, 1.0);
}
)";

inline constexpr const char* kCanvasRectVert = R"(#version 300 es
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
)";

inline constexpr const char* kCommitWetFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uWetTex;
uniform vec3 uColor;
uniform float uOpacity;
uniform int uErase;

in vec2 vUv;

out vec4 fragColor;

void main() {
    float w = texture(uWetTex, vUv).r;
    float a = clamp(w * uOpacity, 0.0, 1.0);
    if (a <= 0.0) {
        discard;
    }
    if (uErase != 0) {
        fragColor = vec4(0.0, 0.0, 0.0, a);
    } else {
        fragColor = vec4(uColor * a, a);
    }
}
)";

inline constexpr const char* kCompositeNormalFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uSrcTex;
uniform float uOpacity;

in vec2 vUv;

out vec4 fragColor;

void main() {
    fragColor = texture(uSrcTex, vUv) * uOpacity;
}
)";

inline constexpr const char* kCompositeMultiplyFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uSrcTex;
uniform sampler2D uDstTex;
uniform float uOpacity;

in vec2 vUv;

out vec4 fragColor;

void main() {
    vec4 s = texture(uSrcTex, vUv) * uOpacity;
    vec4 d = texture(uDstTex, vUv);
    vec3 rgb = s.rgb * d.rgb + s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a);
    float a = s.a + d.a - s.a * d.a;
    fragColor = vec4(clamp(rgb, 0.0, 1.0), clamp(a, 0.0, 1.0));
}
)";

inline constexpr const char* kPresentCanvasVert = R"(#version 300 es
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
)";

inline constexpr const char* kPresentCanvasFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform sampler2D uBelowTex;
uniform sampler2D uActiveTex;
uniform sampler2D uWetTex;
uniform sampler2D uAboveTex;
uniform sampler2D uPaperTex;
uniform vec2 uCanvasSize;
uniform vec3 uPaperColor;
uniform vec3 uStrokeColor;
uniform float uStrokeOpacity;
uniform int uStrokeErase;

in vec2 vUv;

out vec4 fragColor;

void main() {
    float grain = texture(uPaperTex, (vUv * uCanvasSize) / 256.0).r;
    vec3 col = clamp(uPaperColor + (grain - 0.5) * (2.5 / 255.0), 0.0, 1.0);

    vec4 b = texture(uBelowTex, vUv);
    col = b.rgb + col * (1.0 - b.a);

    vec4 act = texture(uActiveTex, vUv);
    float w = texture(uWetTex, vUv).r;
    float wa = clamp(w * uStrokeOpacity, 0.0, 1.0);
    if (wa > 0.0) {
        if (uStrokeErase != 0) {
            act = act * (1.0 - wa);
        } else {
            vec3 srgb = uStrokeColor * wa;
            act = vec4(srgb, wa) + act * (1.0 - wa);
        }
    }
    col = act.rgb + col * (1.0 - act.a);

    vec4 ab = texture(uAboveTex, vUv);
    col = ab.rgb + col * (1.0 - ab.a);

    fragColor = vec4(col, 1.0);
}
)";

inline constexpr const char* kPresentDabsVert = R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aDab; // x, y, radius, flow

uniform mat3 uView;
uniform vec2 uViewportSize;

out vec2 vLocal;
out vec2 vCanvasPos;
out float vRadius;
out float vFlow;

void main() {
    float r = aDab.z;
    float flow = clamp(aDab.w, 0.0, 1.0);
    if (r <= 0.0 || flow <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        vLocal = vec2(0.0);
        vCanvasPos = vec2(0.0);
        vRadius = 0.0;
        vFlow = 0.0;
        return;
    }
    float padR = r + 0.5;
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
}
)";

inline constexpr const char* kPresentDabsFrag = R"(#version 300 es
precision highp float;
precision highp sampler2D;

uniform float uHardness;
uniform float uOpacity;
uniform vec3 uColor;
uniform float uGrainStrength;
uniform sampler2D uPaperTex;

in vec2 vLocal;
in vec2 vCanvasPos;
in float vRadius;
in float vFlow;

out vec4 fragColor;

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

void main() {
    float dist = length(vLocal);
    float cov = dabCoverage(dist, vRadius, uHardness);
    if (cov <= 0.0) {
        discard;
    }
    if (uGrainStrength > 0.0) {
        float grain = texture(uPaperTex, vCanvasPos / 256.0).r;
        cov *= mix(1.0, grain, clamp(uGrainStrength, 0.0, 1.0));
    }
    float c = clamp(cov * vFlow, 0.0, 1.0);
    float a = clamp(c * uOpacity, 0.0, 1.0);
    if (a <= 0.0) {
        discard;
    }
    fragColor = vec4(uColor * a, a);
}
)";

} // namespace esquisse::gles_shaders
