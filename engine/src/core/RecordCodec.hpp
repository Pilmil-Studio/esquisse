#pragma once

#include "brush/BrushParams.hpp"
#include "input/InputStage.hpp"

#include <cstdint>
#include <vector>

namespace esquisse {

inline constexpr std::uint8_t kRecordPayloadVersion = 1;

/*
 * Encodage binaire petit-boutiste des charges utiles du journal (`journal.bin`).
 * Chaque charge utile commence par un octet de version (`kRecordPayloadVersion = 1`).
 *
 * 1. STROKE_BEGIN (75 octets) :
 *    - version:u8 (= 1)
 *    - layer_id:u32
 *    - preset:u8 (0=Pencil, 1=Pen, 2=Brush, 3=Eraser)
 *    - color:u32 (0xAARRGGBB)
 *    - opacity:f32
 *    - seed:u64
 *    - BrushParams (53 octets) :
 *        baseRadius:f32, minRadiusFactor:f32, maxRadiusFactor:f32,
 *        minOpacityFactor:f32, maxOpacityFactor:f32, hardness:f32,
 *        grainStrength:f32, spacingRatio:f32, taperLengthPx:f32,
 *        speedSensitivity:f32, dwellBoost:f32, erase:u8 (0|1),
 *        scatter:f32, angleJitter:f32
 *
 * 2. STROKE_SAMPLES (5 + 24*N octets) :
 *    - version:u8 (= 1)
 *    - count:u32
 *    - count × StrokeSample (24 octets chacun) :
 *        x:f32, y:f32, t:f32, pressure:f32, tilt:f32, orientation:f32
 *
 * 3. STROKE_END / STROKE_CANCEL / UNDO / REDO (1 octet) :
 *    - version:u8 (= 1)
 *
 * 4. LAYER_OP (6 à 15 octets) :
 *    - version:u8 (= 1)
 *    - op:u8 (1=Add, 2=Remove, 3=SetActive, 4=SetProps)
 *    - layer_id:u32
 *    - selon op :
 *      - Add (1) : index:i32 (encodé u32)               -> 10 octets
 *      - Remove (2) / SetActive (3) : (rien)            ->  6 octets
 *      - SetProps (4) : opacity:f32, blend_mode:i32,
 *                       flags:u8 (b0=visible, b1=alpha_lock, b2=clip) -> 15 octets
 */

struct StrokeBeginPayload {
    std::uint32_t layerId = 0;
    std::uint8_t preset = 0;
    std::uint32_t color = 0xFF000000u;
    float opacity = 1.0f;
    std::uint64_t seed = 0;
    BrushParams params{};
};

enum class LayerOpKind : std::uint8_t {
    Add = 1,
    Remove = 2,
    SetActive = 3,
    SetProps = 4
};

struct LayerOpPayload {
    LayerOpKind op = LayerOpKind::Add;
    std::uint32_t layerId = 0;
    std::int32_t index = 0;
    float opacity = 1.0f;
    std::int32_t blendMode = 0;
    bool visible = true;
    bool alphaLock = false;
    bool clip = false;
};

std::vector<std::uint8_t> encodeStrokeBegin(const StrokeBeginPayload& in);
bool decodeStrokeBegin(const std::vector<std::uint8_t>& buf, StrokeBeginPayload& out);

std::vector<std::uint8_t> encodeStrokeSamples(const std::vector<StrokeSample>& samples);
bool decodeStrokeSamples(const std::vector<std::uint8_t>& buf, std::vector<StrokeSample>& out);

std::vector<std::uint8_t> encodeEmptyRecordPayload();
bool decodeEmptyRecordPayload(const std::vector<std::uint8_t>& buf);

std::vector<std::uint8_t> encodeLayerOp(const LayerOpPayload& in);
bool decodeLayerOp(const std::vector<std::uint8_t>& buf, LayerOpPayload& out);

} // namespace esquisse
