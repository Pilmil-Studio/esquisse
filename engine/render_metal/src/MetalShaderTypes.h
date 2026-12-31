#pragma once
// Uniformes partagés entre MetalRenderBackend.mm et MetalShaders.metal (mêmes types <simd/simd.h> des deux côtés,
// donc même disposition mémoire). Les membres sont rangés du plus aligné au moins aligné.
#include <simd/simd.h>

typedef struct {
    simd_float4 baseColor;
    simd_float4 jitterAmp;
    simd_float2 canvasSize;
    float hardness;
    float grainStrength;
    int grainAnchor;        // 0 : Stroke, 1 : Canvas
    int jitterOn;
    int dualTipShape;       // < 0 = aucun
    float dualTipScale;
    float dualTipStrength;
    float dualGrain;
    float dualGrainScale;
    float contourNoise;
    int bitmapTipOn;
    unsigned int strokeSeed16;
    unsigned int dabBaseIndex;
    int hasDabIndices;
    int pad0_;
    int pad1_;
} EsqStampUniforms;

typedef struct {
    simd_float4 color;      // rgb non prémultiplié
    float opacity;
    int erase;
    int alphaLock;
    int pigment;
} EsqStroke;

// Ce que l'affichage et le mode final doivent savoir en plus pour montrer le trait en cours comme il sera fusionné.
typedef struct {
    simd_float2 cloneOffset;
    int useClone;
    int useWetCol;          // couleur par pixel (gigue)
    int tileableMode;
    int pad_;
} EsqLive;

typedef struct {
    EsqStroke stroke;
    simd_int2 origin;       // coin de la zone dans la toile (pixels)
    simd_int2 size;         // zone à écrire
    simd_float2 cloneOffset;
    simd_int2 canvasSize;
    int hasSel;
    int hasWetCol;
    int useClone;
    int hasCloneTex;
    int tileableMode;       // 0 = off, 1 = X+Y, 2 = X seul, 3 = Y seul
    int pad0_;
    int pad1_;
    int pad2_;
} EsqCommitUniforms;

typedef struct {
    simd_float4 frame;      // cos, sin, invAspect, useFrame
    simd_int2 dstOrigin;
    simd_int2 size;
    simd_int2 canvasSize;
    simd_float2 dabCenter;
    simd_float2 cloneOffset;
    float radius;
    float hardness;
    float flow;
    float opacity;
    float contourNoise;
    float dualTipScale;
    float dualTipStrength;
    float dualGrain;
    float dualGrainScale;
    int dualTipShape;
    int tipShape;
    int isElliptical;
    int bitmapTipOn;
    int hasSel;
    int hasCloneTex;
    int alphaLock;
    int tileableMode;
    unsigned int strokeSeed16;
    unsigned int dabIndex;
    int pad_;
} EsqCloneUniforms;

typedef struct {
    simd_int2 readOrigin;   // origine dans la texture de destination lue
    simd_int2 writeOrigin;  // origine dans la texture écrite
    simd_int2 size;
    float opacity;
    int blendMode;
    int hasClip;
    int hasMask;            // masque de groupe (texture 4) appliqué en premier, arrondi à l'octet
} EsqBlendUniforms;

// Fin d'un groupe Transmettre partiel : acc' = S + (acc - S) × k (mode final de groupe).
typedef struct {
    simd_int2 size;
    float opacity;          // opacité 8 bits normalisée
    int hasMask;
} EsqPassUniforms;

typedef struct {
    EsqStroke stroke;
    simd_int2 origin;
    simd_int2 size;
    float activeOpacity;
    int activeClipped;
    int hasClipBase;
    int hasSel;
    int stage;              // 0 : below + actif ; 1 : below seul ; 2 : actif seul (source prémultipliée)
    int maskTarget;         // cible Masque : le calque est multiplié par le niveau du masque (canal R)
    int pad0_;
    int pad1_;
} EsqFinalUniforms;

typedef struct {
    simd_float4 frame;      // cos, sin, 1 / aspect (0 = rond)
    simd_int2 dstOrigin;
    simd_int2 size;
    simd_int2 srcOrigin;
    simd_int2 srcSize;
    simd_int2 canvasSize;
    simd_float2 dabCenter;
    simd_float2 delta;
    float radius;
    float hardness;
    float flow;
    float strength;
    int tipShape;
    int hasSel;
} EsqDirectUniforms;

typedef struct {
    simd_float3x3 view;     // toile → écran
    simd_float2 canvasSize;
    simd_float2 viewportSize;
} EsqViewUniforms;

typedef struct {
    EsqStroke stroke;
    simd_float4 paperColor;
    simd_float4 gridColor;
    simd_float4 view2x2;    // m00, m01, m10, m11
    simd_float4 invView2x2;
    simd_float4 liftInv;    // M⁻¹ : a', b', c', d'
    simd_float4 veilInv;
    simd_float2 liftInvT;
    simd_float2 veilInvT;
    simd_float2 liftOrigin;
    simd_float2 liftTexSize;
    simd_float2 canvasSize;
    float paperGrain;
    float activeOpacity;
    float gridSpacing;
    float liftTexel;
    float veilAlpha;
    int activeClipped;
    int hasClipBase;
    int finalMode;
    int activeBlendMode;   // hors mode final
    int grayscale;
    int negative;
    int gridType;
    int hasSel;
    int hasLift;
    int veilMode;
    int maskTarget;         // cible Masque : le calque affiché est multiplié par le niveau du masque (canal R)
} EsqPresentUniforms;

typedef struct {
    simd_float4 color;
    simd_float2 canvasSize;
    float hardness;
    float opacity;
    float grainStrength;
    float grainLift;        // < 0 : non ; sinon gomme « mie de pain », opacité du calque
    float contourNoise;
    float dualTipScale;
    float dualTipStrength;
    float dualGrain;
    float dualGrainScale;
    int dualTipShape;
    int bitmapTipOn;
    unsigned int strokeSeed16;
    int hasSel;
    int activeClipped;
    int hasClipBase;
    int grayscale;
    int negative;
    int pad_;
} EsqDabUniforms;
