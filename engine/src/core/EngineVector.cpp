#include "core/Engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "doc/posix_io.hpp"
#include "formats/PngCodec.hpp"
#include "formats/Premul.hpp"
#include "formats/SvgCodec.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"
#include "vector/VectorCut.hpp"
#include "vector/VectorFitting.hpp"
#include "vector/VectorRasterizer.hpp"

namespace esquisse {

namespace {

constexpr int kTile = static_cast<int>(kTileWidth);
constexpr const char* kJournalName = "journal.bin";

int formatErrorToEsVec(formats::FormatError err) noexcept {
    switch (err) {
    case formats::FormatError::Ok: return ES_OK;
    case formats::FormatError::IoError: return ES_ERR_IO;
    case formats::FormatError::Corrupted: return ES_ERR_CORRUPTED;
    case formats::FormatError::InvalidArgument: return ES_ERR_ARGUMENT;
    case formats::FormatError::MemoryLimit: return ES_ERR_MEMORY;
    case formats::FormatError::LimitExceeded: return ES_ERR_LIMIT;
    case formats::FormatError::Unsupported: return ES_ERR_UNSUPPORTED;
    default: return ES_ERR_IO;
    }
}

bool readPathFromC(const es_vector_path_header* header,
                   const es_vector_node* nodes,
                   int nodeCount,
                   VectorPath& out) {
    if (header == nullptr || header->struct_size < sizeof(es_vector_path_header) ||
        nodeCount < 0 || static_cast<std::uint32_t>(nodeCount) > kMaxVectorNodesPerPath ||
        (nodeCount > 0 && nodes == nullptr)) {
        return false;
    }
    VectorPath p;
    p.id = header->id;
    p.stroke_argb = header->stroke_argb;
    p.fill_argb = header->fill_argb;
    p.stroke_width = header->stroke_width;
    p.opacity = header->opacity;
    p.cap = static_cast<std::uint8_t>(std::clamp(header->cap, 0, 2));
    p.join = static_cast<std::uint8_t>(std::clamp(header->join, 0, 2));
    p.closed = header->closed != 0;
    p.variable_width = header->variable_width != 0;
    p.nodes.resize(static_cast<std::size_t>(nodeCount));
    for (int i = 0; i < nodeCount; ++i) {
        const es_vector_node& sn = nodes[i];
        p.nodes[static_cast<std::size_t>(i)] =
            VectorNode{sn.x, sn.y, sn.in_x, sn.in_y, sn.out_x, sn.out_y, sn.width};
    }
    if (!vector_io::isValidPath(p) || !vector_io::isWithinCoordRange(p)) return false;
    out = std::move(p);
    return true;
}

VectorBounds unionVecBounds(const VectorBounds& a, const VectorBounds& b) noexcept {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return VectorBounds{std::min(a.x0, b.x0), std::min(a.y0, b.y0),
                        std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}

bool isVectorizableBrushPreset(std::uint8_t preset) noexcept {
    switch (preset) {
    case ES_BRUSH_PENCIL:
    case ES_BRUSH_PEN:
    case ES_BRUSH_BRUSH:
    case ES_BRUSH_MARKER:
    case ES_BRUSH_SOFT:
    case ES_BRUSH_G_PEN:
    case ES_BRUSH_BRUSH_PEN:
    case ES_BRUSH_MECHANICAL_PENCIL:
    case ES_BRUSH_CALLIGRAPHY:
        return true;
    default:
        return false;
    }
}

void transformPointBySym(float x, float y, int mode, float cx, float cy, int radialCount, int branch,
                         float& ox, float& oy) noexcept {
    ox = x;
    oy = y;
    switch (mode) {
    case ES_SYM_VERTICAL:
        if (branch == 1) ox = 2.0f * cx - x;
        break;
    case ES_SYM_HORIZONTAL:
        if (branch == 1) oy = 2.0f * cy - y;
        break;
    case ES_SYM_BOTH:
        if (branch == 1 || branch == 3) ox = 2.0f * cx - x;
        if (branch == 2 || branch == 3) oy = 2.0f * cy - y;
        break;
    case ES_SYM_RADIAL: {
        const int n = std::max(2, radialCount);
        const float angle = (2.0f * 3.14159265358979323846f * static_cast<float>(branch)) / static_cast<float>(n);
        const float cs = std::cos(angle);
        const float sn = std::sin(angle);
        const float dx = x - cx;
        const float dy = y - cy;
        ox = cx + dx * cs - dy * sn;
        oy = cy + dx * sn + dy * cs;
        break;
    }
    default:
        break;
    }
}

int symBranchCountLocal(int mode, int radialCount) noexcept {
    switch (mode) {
    case ES_SYM_VERTICAL:
    case ES_SYM_HORIZONTAL:
        return 2;
    case ES_SYM_BOTH:
        return 4;
    case ES_SYM_RADIAL:
        return std::clamp(radialCount, 2, 16);
    default:
        return 1;
    }
}

VectorPath transformVectorPathSym(const VectorPath& src, int mode, float cx, float cy, int radialCount, int branch) {
    if (branch == 0 || mode == ES_SYM_NONE) return src;
    VectorPath out = src;
    for (VectorNode& n : out.nodes) {
        transformPointBySym(n.x, n.y, mode, cx, cy, radialCount, branch, n.x, n.y);
        transformPointBySym(n.in_x, n.in_y, mode, cx, cy, radialCount, branch, n.in_x, n.in_y);
        transformPointBySym(n.out_x, n.out_y, mode, cx, cy, radialCount, branch, n.out_x, n.out_y);
    }
    return out;
}

} // namespace

// --- Rastérisation tuilée ---

void Engine::rasterizeVectorLayerTiles(std::uint32_t layerId,
                                       const void* dirtyBoundsPtr,
                                       UndoEntry* undoEntry,
                                       bool updateBackend) {
    const int idx = findLayerIndex(layerId);
    if (idx < 0 || !tileStore_) return;
    const LayerState& layer = layers_[static_cast<std::size_t>(idx)];
    const std::uint16_t lid = static_cast<std::uint16_t>(layerId);

    int tx0 = 0, ty0 = 0;
    int tx1 = static_cast<int>(tilesX_) - 1;
    int ty1 = static_cast<int>(tilesY_) - 1;
    if (dirtyBoundsPtr != nullptr) {
        const auto& b = *static_cast<const VectorBounds*>(dirtyBoundsPtr);
        if (b.empty()) return;
        tx0 = std::max(0, static_cast<int>(std::floor(b.x0)) / kTile);
        ty0 = std::max(0, static_cast<int>(std::floor(b.y0)) / kTile);
        tx1 = std::min(static_cast<int>(tilesX_) - 1, static_cast<int>(std::floor(b.x1)) / kTile);
        ty1 = std::min(static_cast<int>(tilesY_) - 1, static_cast<int>(std::floor(b.y1)) / kTile);
        if (tx1 < tx0 || ty1 < ty0) return;
    }

    std::vector<std::uint8_t> tileBuf(kTileBytes);
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
            if (undoEntry != nullptr) {
                captureInto(*undoEntry, key);
                spillGrowingEntry(*undoEntry);
            }
            const bool nonEmpty = layer.has_vector &&
                                  rasterizeVectorTile(layer.vector_data, tx, ty,
                                                      static_cast<int>(cfg_.canvas_w),
                                                      static_cast<int>(cfg_.canvas_h),
                                                      tileBuf.data());
            storeTile(key, nonEmpty ? tileBuf.data() : nullptr);
            dirtyKeys_.insert(key);
            if (updateBackend && backendReady() && layerId == activeLayerId_) {
                backend_->uploadActiveTile(tx, ty, nonEmpty ? tileBuf.data() : nullptr);
            }
        }
    }
    if (updateBackend && backendReady()) {
        syncBackendLayersAndComposites();
    }
}

// --- API publique Engine ---

bool Engine::isVectorLayer(std::uint32_t layerId) const noexcept {
    const int idx = findLayerIndex(layerId);
    return idx >= 0 && layers_[static_cast<std::size_t>(idx)].isVector();
}

bool Engine::cutsVectorPaths(std::uint32_t layerId, int brush, bool mask) const noexcept {
    return !mask && isVectorLayer(layerId) && (brush == ES_BRUSH_ERASER || brush == ES_BRUSH_KNEADED_ERASER);
}

int Engine::vectorLayerAdd(int parentId, int indexInParent) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    if (parentId < 0 || (parentId > 0 && !isGroupNode(parentId))) return ES_ERR_ARGUMENT;
    const auto parent = static_cast<std::uint32_t>(parentId);
    if (indexInParent < -1 || indexInParent > static_cast<int>(childIndices(parent).size())) {
        return ES_ERR_ARGUMENT;
    }
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;
    if (nextLayerId_ > 0xFFFEu) return ES_ERR_MEMORY;

    VectorOpRecord rec{};
    rec.op = 1u;
    rec.layerId = nextLayerId_;
    rec.parentId = parent;
    rec.indexInParent = indexInParent;

    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc != ES_OK) return rc;
    lastCompletedSeq_ = seq;
    return static_cast<int>(rec.layerId);
}

int Engine::vectorPathCount(int layerId) const noexcept {
    if (!docOpen_) return ES_ERR_STATE;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    return static_cast<int>(layers_[static_cast<std::size_t>(idx)].vector_data.paths.size());
}

int Engine::vectorPathGet(int layerId, int pathIndex,
                          es_vector_path_header* outHeader,
                          es_vector_node* outNodes,
                          int maxNodes) const noexcept {
    if (!docOpen_) return ES_ERR_STATE;
    if (outHeader == nullptr || outHeader->struct_size < sizeof(es_vector_path_header)) return ES_ERR_ARGUMENT;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    const auto& paths = layers_[static_cast<std::size_t>(idx)].vector_data.paths;
    if (pathIndex < 0 || pathIndex >= static_cast<int>(paths.size())) return ES_ERR_ARGUMENT;
    const VectorPath& p = paths[static_cast<std::size_t>(pathIndex)];
    es_vector_path_header h{};
    h.struct_size = outHeader->struct_size;
    h.id = p.id;
    h.stroke_argb = p.stroke_argb;
    h.fill_argb = p.fill_argb;
    h.stroke_width = p.stroke_width;
    h.opacity = p.opacity;
    h.cap = p.cap;
    h.join = p.join;
    h.closed = p.closed ? 1 : 0;
    h.variable_width = p.variable_width ? 1 : 0;
    h.node_count = static_cast<int>(p.nodes.size());
    *outHeader = h;
    if (outNodes != nullptr && maxNodes > 0) {
        const int copyN = std::min(maxNodes, static_cast<int>(p.nodes.size()));
        for (int i = 0; i < copyN; ++i) {
            const VectorNode& n = p.nodes[static_cast<std::size_t>(i)];
            outNodes[i] = es_vector_node{n.x, n.y, n.in_x, n.in_y, n.out_x, n.out_y, n.width};
        }
    }
    return ES_OK;
}

int Engine::vectorPathHit(int layerId, float cx, float cy, float tolerancePx) const noexcept {
    if (!docOpen_) return ES_ERR_STATE;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    return hitTestVectorLayer(layers_[static_cast<std::size_t>(idx)].vector_data, cx, cy, tolerancePx);
}

int Engine::vectorPathAdd(int layerId,
                          const es_vector_path_header* header,
                          const es_vector_node* nodes,
                          int nodeCount) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    if (layers_[static_cast<std::size_t>(idx)].vector_data.paths.size() >= kMaxVectorPathsPerLayer) {
        return ES_ERR_LIMIT;
    }
    VectorPath p;
    if (!readPathFromC(header, nodes, nodeCount, p)) return ES_ERR_ARGUMENT;

    VectorOpRecord rec{};
    rec.op = 2u;
    rec.layerId = static_cast<std::uint32_t>(layerId);
    rec.path = std::move(p);
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc == ES_OK) lastCompletedSeq_ = seq;
    return rc;
}

int Engine::vectorPathUpdate(int layerId, int pathIndex,
                             const es_vector_path_header* header,
                             const es_vector_node* nodes,
                             int nodeCount) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    const auto& paths = layers_[static_cast<std::size_t>(idx)].vector_data.paths;
    if (pathIndex < 0 || pathIndex >= static_cast<int>(paths.size())) return ES_ERR_ARGUMENT;
    VectorPath p;
    if (!readPathFromC(header, nodes, nodeCount, p)) return ES_ERR_ARGUMENT;
    p.id = paths[static_cast<std::size_t>(pathIndex)].id;

    VectorOpRecord rec{};
    rec.op = 3u;
    rec.layerId = static_cast<std::uint32_t>(layerId);
    rec.pathIndex = pathIndex;
    rec.path = std::move(p);
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc == ES_OK) lastCompletedSeq_ = seq;
    return rc;
}

int Engine::vectorPathRemove(int layerId, int pathIndex) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    const auto& paths = layers_[static_cast<std::size_t>(idx)].vector_data.paths;
    if (pathIndex < 0 || pathIndex >= static_cast<int>(paths.size())) return ES_ERR_ARGUMENT;

    VectorOpRecord rec{};
    rec.op = 4u;
    rec.layerId = static_cast<std::uint32_t>(layerId);
    rec.pathIndex = pathIndex;
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc == ES_OK) lastCompletedSeq_ = seq;
    return rc;
}

int Engine::vectorPathTranslate(int layerId, int pathIndex, float dx, float dy) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    if (!std::isfinite(dx) || !std::isfinite(dy)) return ES_ERR_ARGUMENT;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    const auto& paths = layers_[static_cast<std::size_t>(idx)].vector_data.paths;
    if (pathIndex < 0 || pathIndex >= static_cast<int>(paths.size())) return ES_ERR_ARGUMENT;
    VectorPath moved = paths[static_cast<std::size_t>(pathIndex)];
    for (VectorNode& n : moved.nodes) {
        n.x += dx; n.y += dy;
        n.in_x += dx; n.in_y += dy;
        n.out_x += dx; n.out_y += dy;
    }
    if (!vector_io::isWithinCoordRange(moved)) return ES_ERR_ARGUMENT;

    VectorOpRecord rec{};
    rec.op = 5u;
    rec.layerId = static_cast<std::uint32_t>(layerId);
    rec.pathIndex = pathIndex;
    rec.dx = dx;
    rec.dy = dy;
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc == ES_OK) lastCompletedSeq_ = seq;
    return rc;
}

int Engine::vectorEraseIntersection(int layerId, float cx, float cy, float tolerancePx) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;
    const VectorLayerData& data = layers_[static_cast<std::size_t>(idx)].vector_data;
    VectorPathCut cut;
    const IntersectionErase found = eraseBetweenIntersections(data, cx, cy, tolerancePx, cut);
    if (found == IntersectionErase::Miss) return 0;
    if (found == IntersectionErase::TooComplex) return ES_ERR_LIMIT;
    if (data.paths.size() + cut.pieces.size() > kMaxVectorPathsPerLayer + 1u) return ES_ERR_LIMIT;

    VectorOpRecord rec{};
    rec.op = 8u;
    rec.layerId = static_cast<std::uint32_t>(layerId);
    rec.pathIndex = cut.pathIndex;
    rec.pieces = std::move(cut.pieces);
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc != ES_OK) return rc;
    lastCompletedSeq_ = seq;
    return 1;
}

int Engine::vectorLayerRasterize(int layerId) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    const int idx = layerId > 0 ? findLayerIndex(static_cast<std::uint32_t>(layerId)) : -1;
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return ES_ERR_ARGUMENT;

    VectorOpRecord rec{};
    rec.op = 6u;
    rec.layerId = static_cast<std::uint32_t>(layerId);
    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc == ES_OK) lastCompletedSeq_ = seq;
    return rc;
}

int Engine::executeVectorOp(const VectorOpRecord& rec, bool recordUndo, bool updateBackend) {
    if (rec.op == 1u) {
        if (findLayerIndex(rec.layerId) >= 0) return ES_ERR_CORRUPTED;
        LayerState node;
        node.id = rec.layerId;
        node.kind = kNodeVector;
        node.parent_id = rec.parentId;
        node.opacity = 1.0f;
        node.blend_mode = ES_BLEND_NORMAL;
        node.visible = true;
        node.name = "Vecteur " + std::to_string(rec.layerId);
        node.has_vector = true;
        node.vector_data = VectorLayerData{};
        int insertAt = static_cast<int>(layers_.size());
        if (rec.parentId == 0u) {
            const auto roots = childIndices(0u);
            if (rec.indexInParent >= 0 && rec.indexInParent < static_cast<int>(roots.size())) {
                insertAt = static_cast<int>(roots[static_cast<std::size_t>(rec.indexInParent)]);
            }
        } else {
            const int pIdx = findLayerIndex(rec.parentId);
            if (pIdx < 0) return ES_ERR_CORRUPTED;
            const auto kids = childIndices(rec.parentId);
            if (rec.indexInParent >= 0 && rec.indexInParent < static_cast<int>(kids.size())) {
                insertAt = static_cast<int>(kids[static_cast<std::size_t>(rec.indexInParent)]);
            } else {
                insertAt = subtreeEnd(pIdx);
            }
        }
        insertAt = std::clamp(insertAt, 0, static_cast<int>(layers_.size()));
        layers_.insert(layers_.begin() + insertAt, std::move(node));
        normalizeLayerTree(layers_);
        nextLayerId_ = std::max(nextLayerId_, rec.layerId + 1u);
        activeLayerId_ = rec.layerId;
        if (recordUndo) {
            UndoEntry entry;
            entry.layerChange = LayerChange::Remove;
            entry.layerState.id = rec.layerId;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
        if (updateBackend && backendReady()) {
            uploadActiveLayerToBackend(true);
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }

    if (rec.op == 7u && findLayerIndex(rec.layerId) < 0) {
        // Import SVG : création atomique du calque vectoriel rempli en une seule étape d'historique.
        LayerState node;
        node.id = rec.layerId;
        node.kind = kNodeVector;
        node.parent_id = rec.parentId;
        node.opacity = 1.0f;
        node.blend_mode = ES_BLEND_NORMAL;
        node.visible = true;
        node.name = "SVG " + std::to_string(rec.layerId);
        node.has_vector = true;
        node.vector_data = rec.layerData;
        int insertAt = static_cast<int>(layers_.size());
        if (rec.parentId == 0u) {
            const auto roots = childIndices(0u);
            if (rec.indexInParent >= 0 && rec.indexInParent < static_cast<int>(roots.size())) {
                insertAt = static_cast<int>(roots[static_cast<std::size_t>(rec.indexInParent)]);
            }
        } else {
            const int pIdx = findLayerIndex(rec.parentId);
            if (pIdx < 0) return ES_ERR_CORRUPTED;
            const auto kids = childIndices(rec.parentId);
            if (rec.indexInParent >= 0 && rec.indexInParent < static_cast<int>(kids.size())) {
                insertAt = static_cast<int>(kids[static_cast<std::size_t>(rec.indexInParent)]);
            } else {
                insertAt = subtreeEnd(pIdx);
            }
        }
        insertAt = std::clamp(insertAt, 0, static_cast<int>(layers_.size()));
        layers_.insert(layers_.begin() + insertAt, std::move(node));
        normalizeLayerTree(layers_);
        nextLayerId_ = std::max(nextLayerId_, rec.layerId + 1u);
        activeLayerId_ = rec.layerId;
        rasterizeVectorLayerTiles(rec.layerId, nullptr, nullptr, updateBackend);
        if (recordUndo) {
            UndoEntry entry;
            entry.layerChange = LayerChange::Remove;
            entry.layerState.id = rec.layerId;
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
        if (updateBackend && backendReady()) {
            uploadActiveLayerToBackend(true);
            syncBackendLayersAndComposites();
        }
        return ES_OK;
    }

    const int idx = findLayerIndex(rec.layerId);
    if (idx < 0) return ES_ERR_CORRUPTED;
    LayerState& layer = layers_[static_cast<std::size_t>(idx)];
    if (!layer.isVector()) return ES_ERR_CORRUPTED;

    UndoEntry entry;
    entry.layerState.id = layer.id;
    entry.layerState.kind = layer.kind;
    entry.layerState.has_vector = layer.has_vector;
    entry.layerState.vector_data = layer.vector_data;
    entry.layerState.has_text = layer.has_text;
    entry.layerState.text = layer.text;
    entry.layerState.has_adjust = layer.has_adjust;
    entry.layerState.adjust = layer.adjust;

    VectorBounds dirty{};
    bool needFullRaster = false;
    switch (rec.op) {
    case 2u: { // AddPath
        VectorPath p = rec.path;
        p.id = layer.vector_data.next_path_id++;
        dirty = vectorPathBounds(p);
        layer.vector_data.paths.push_back(std::move(p));
        break;
    }
    case 3u: { // UpdatePath
        if (rec.pathIndex < 0 || rec.pathIndex >= static_cast<int>(layer.vector_data.paths.size())) {
            return ES_ERR_CORRUPTED;
        }
        VectorPath& dst = layer.vector_data.paths[static_cast<std::size_t>(rec.pathIndex)];
        dirty = unionVecBounds(vectorPathBounds(dst), vectorPathBounds(rec.path));
        const std::uint32_t keepId = dst.id;
        dst = rec.path;
        dst.id = keepId;
        break;
    }
    case 4u: { // RemovePath
        if (rec.pathIndex < 0 || rec.pathIndex >= static_cast<int>(layer.vector_data.paths.size())) {
            return ES_ERR_CORRUPTED;
        }
        dirty = vectorPathBounds(layer.vector_data.paths[static_cast<std::size_t>(rec.pathIndex)]);
        layer.vector_data.paths.erase(layer.vector_data.paths.begin() + rec.pathIndex);
        break;
    }
    case 5u: { // TranslatePath
        if (rec.pathIndex < 0 || rec.pathIndex >= static_cast<int>(layer.vector_data.paths.size())) {
            return ES_ERR_CORRUPTED;
        }
        VectorPath& dst = layer.vector_data.paths[static_cast<std::size_t>(rec.pathIndex)];
        const VectorBounds oldB = vectorPathBounds(dst);
        for (VectorNode& n : dst.nodes) {
            n.x += rec.dx; n.y += rec.dy;
            n.in_x += rec.dx; n.in_y += rec.dy;
            n.out_x += rec.dx; n.out_y += rec.dy;
        }
        dirty = unionVecBounds(oldB, vectorPathBounds(dst));
        break;
    }
    case 6u: { // Rasterize
        layer.kind = kNodeLayer;
        layer.has_vector = false;
        layer.vector_data = VectorLayerData{};
        if (recordUndo) {
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
        if (updateBackend && backendReady()) syncBackendLayersAndComposites();
        return ES_OK;
    }
    case 8u: { // SplitPath
        auto& paths = layer.vector_data.paths;
        if (rec.pathIndex < 0 || rec.pathIndex >= static_cast<int>(paths.size())) return ES_ERR_CORRUPTED;
        dirty = vectorPathBounds(paths[static_cast<std::size_t>(rec.pathIndex)]);
        auto at = paths.erase(paths.begin() + rec.pathIndex);
        for (const VectorPath& piece : rec.pieces) {
            VectorPath p = piece;
            p.id = layer.vector_data.next_path_id++;
            dirty = unionVecBounds(dirty, vectorPathBounds(p));
            at = paths.insert(at, std::move(p)) + 1;
        }
        break;
    }
    case 7u: { // ReplaceLayerData
        layer.vector_data = rec.layerData;
        needFullRaster = true;
        break;
    }
    default:
        return ES_ERR_CORRUPTED;
    }

    rasterizeVectorLayerTiles(rec.layerId,
                              needFullRaster ? nullptr : &dirty,
                              recordUndo ? &entry : nullptr,
                              updateBackend);
    if (recordUndo) {
        undoStack_.push_back(std::move(entry));
        redoStack_.clear();
        enforceUndoLimits();
    }
    return ES_OK;
}

void Engine::commitVectorStroke(const CanvasRect& clearRect) {
    if (backendReady() && !clearRect.empty()) {
        backend_->clearWet(clearRect);
    }
    applyVectorStroke(strokeLayerId_, strokeBrushSamples_, strokeBrush_, strokeParams_,
                      strokeColor_, strokeOpacity_, strokeSymmetry_, true, true, backendReady());
}

void Engine::applyVectorStroke(std::uint32_t layerId,
                               const std::vector<BrushSample>& samples,
                               int preset,
                               const BrushParams& params,
                               std::uint32_t color,
                               float opacity,
                               const SymmetryOptions& sym,
                               bool vectorCut,
                               bool recordUndo,
                               bool updateBackend) {
    const int idx = findLayerIndex(layerId);
    if (idx < 0 || !layers_[static_cast<std::size_t>(idx)].isVector()) return;
    LayerState& layer = layers_[static_cast<std::size_t>(idx)];

    UndoEntry entry;
    entry.layerState.id = layer.id;
    entry.layerState.kind = layer.kind;
    entry.layerState.has_vector = layer.has_vector;
    entry.layerState.vector_data = layer.vector_data;
    entry.layerState.has_text = layer.has_text;
    entry.layerState.text = layer.text;
    entry.layerState.has_adjust = layer.has_adjust;
    entry.layerState.adjust = layer.adjust;

    const bool isEraser = (preset == ES_BRUSH_ERASER || preset == ES_BRUSH_KNEADED_ERASER);
    VectorBounds dirty{};
    bool changed = false;

    if (isEraser) {
        vectorEraserSkipped_ = 0;
        const int branches = symBranchCountLocal(sym.mode, sym.radialCount);
        std::vector<std::pair<float, float>> poly;
        poly.reserve(samples.size());
        for (int b = 0; b < branches; ++b) {
            poly.clear();
            for (const BrushSample& s : samples) {
                float ox = s.x, oy = s.y;
                transformPointBySym(s.x, s.y, sym.mode, sym.cx, sym.cy, sym.radialCount, b, ox, oy);
                poly.emplace_back(ox, oy);
            }
            const float r = std::max(1.0f, params.baseRadius * 0.85f);
            std::vector<VectorPath> pieces;
            const EraserStroke shape(vectorCut ? poly : std::vector<std::pair<float, float>>{});
            for (auto it = layer.vector_data.paths.begin(); it != layer.vector_data.paths.end();) {
                if (vectorCut && it->hasStroke() && it->nodes.size() >= 2u) {
                    const EraserCut outcome = shape.cut(
                        *it, r, pieces, kMaxVectorPathsPerLayer + 1u - layer.vector_data.paths.size());
                    if (outcome != EraserCut::Cut) {
                        if (outcome == EraserCut::TooComplex) ++vectorEraserSkipped_;
                        ++it;
                        continue;
                    }
                    dirty = unionVecBounds(dirty, vectorPathBounds(*it));
                    it = layer.vector_data.paths.erase(it);
                    for (VectorPath& piece : pieces) {
                        piece.id = layer.vector_data.next_path_id++;
                        it = layer.vector_data.paths.insert(it, std::move(piece)) + 1;
                    }
                    changed = true;
                } else if (doesPolylineIntersectPath(poly, r, *it)) {
                    dirty = unionVecBounds(dirty, vectorPathBounds(*it));
                    it = layer.vector_data.paths.erase(it);
                    changed = true;
                } else {
                    ++it;
                }
            }
        }
    } else if (layer.vector_data.paths.size() < kMaxVectorPathsPerLayer && !samples.empty()) {
        const float diameterPx = std::max(0.5f, params.baseRadius * 2.0f);
        const std::uint32_t opaqueRgb = color | 0xFF000000u;
        const VectorPath basePath = fitSamplesToVectorPath(samples, opaqueRgb, diameterPx, opacity, false);
        if (!basePath.nodes.empty()) {
            const int branches = symBranchCountLocal(sym.mode, sym.radialCount);
            for (int b = 0; b < branches && layer.vector_data.paths.size() < kMaxVectorPathsPerLayer; ++b) {
                VectorPath branchPath =
                    transformVectorPathSym(basePath, sym.mode, sym.cx, sym.cy, sym.radialCount, b);
                branchPath.id = layer.vector_data.next_path_id++;
                dirty = unionVecBounds(dirty, vectorPathBounds(branchPath));
                layer.vector_data.paths.push_back(std::move(branchPath));
                changed = true;
            }
        }
    }

    if (changed && !dirty.empty()) {
        rasterizeVectorLayerTiles(layerId, &dirty, recordUndo ? &entry : nullptr, updateBackend);
        if (recordUndo) {
            undoStack_.push_back(std::move(entry));
            redoStack_.clear();
            enforceUndoLimits();
        }
    }
}

// --- Export SVG hybride (Options B + A) ---

// Garde-fou de l'option A : un pixel hors de toute boîte de trait (import ORA/PSD...) n'a pas de <path> pour le porter.
bool Engine::pathsCoverLayerPixels(std::uint32_t layerId, const std::vector<VectorPath>& paths) const {
    std::vector<VectorBounds> boxes;
    boxes.reserve(paths.size());
    for (const VectorPath& p : paths) {
        VectorBounds b = vectorPathBounds(p);
        const float margin = p.stroke_width + 4.0f;   // le tampon de la brosse peut dépasser la largeur ajustée
        boxes.push_back(VectorBounds{b.x0 - margin, b.y0 - margin, b.x1 + margin, b.y1 + margin});
    }
    std::vector<std::uint8_t> tile(kTileBytes);
    std::vector<std::uint8_t> covered(kTilePixels);
    const auto clampLocal = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, static_cast<float>(kTile))); };
    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
            const TileKey key = makeTileKey(static_cast<std::uint16_t>(layerId), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty));
            if (tileStore_->state(key) == TileState::Empty) continue;
            tileStore_->read(key, tile.data());
            std::fill(covered.begin(), covered.end(), 0u);
            const float ox = static_cast<float>(tx * kTile);
            const float oy = static_cast<float>(ty * kTile);
            for (const VectorBounds& b : boxes) {
                const int x0 = clampLocal(std::floor(b.x0 - ox));
                const int x1 = clampLocal(std::ceil(b.x1 - ox));
                const int y1 = clampLocal(std::ceil(b.y1 - oy));
                for (int y = clampLocal(std::floor(b.y0 - oy)); y < y1 && x0 < x1; ++y) {
                    std::memset(covered.data() + static_cast<std::size_t>(y * kTile + x0), 1,
                                static_cast<std::size_t>(x1 - x0));
                }
            }
            for (std::size_t i = 0; i < kTilePixels; ++i) {
                if (tile[i * 4u + 3u] != 0u && covered[i] == 0u) return false;
            }
        }
    }
    return true;
}

int Engine::exportSvg(const char* path, int flags) {
    if (path == nullptr || path[0] == '\0') return ES_ERR_ARGUMENT;
    if (!docOpen_ || !tileStore_) return ES_ERR_STATE;
    flushAndCollectReadbacks();

    const bool withPaper = (flags & ES_SVG_EXPORT_WITH_PAPER) != 0;
    const bool vectorizeJournal = (flags & ES_SVG_EXPORT_VECTORIZE_JOURNAL) != 0;
    const bool embedRaster = (flags & ES_SVG_EXPORT_EMBED_RASTER) != 0;

    // Option A : reconstruire les traits vectoriels des calques pixels éligibles depuis le journal actif.
    std::unordered_map<std::uint32_t, std::vector<VectorPath>> journalPathsByLayer;
    std::unordered_set<std::uint32_t> taintedLayers;
    if (vectorizeJournal && !docDir_.empty()) {
        const JournalReadResult jr = JournalReader::readFrom(detail::joinPath(docDir_, kJournalName), 0);
        if (jr.status == DocStatus::Ok) {
            bool inStroke = false;
            bool curEligible = false;
            StrokeBeginPayload curBegin{};
            std::vector<BrushSample> curSamples;
            for (const JournalRecord& rec : jr.records) {
                switch (rec.type) {
                case RecordType::STROKE_BEGIN:
                    inStroke = decodeStrokeBegin(rec.payload, curBegin);
                    curSamples.clear();
                    curEligible = inStroke && !curBegin.targetMask &&
                                  isVectorizableBrushPreset(curBegin.preset) &&
                                  curBegin.selection.whole;
                    if (inStroke && !curEligible) taintedLayers.insert(curBegin.layerId);
                    break;
                case RecordType::STROKE_SAMPLES:
                    if (inStroke && curEligible) {
                        std::vector<StrokeSample> decoded;
                        if (decodeStrokeSamples(rec.payload, decoded)) {
                            for (const StrokeSample& s : decoded) {
                                curSamples.push_back(BrushSample{s.x, s.y, s.t, s.pressure, s.tilt, s.orientation});
                            }
                        } else {
                            curEligible = false;
                        }
                    }
                    break;
                case RecordType::STROKE_CANCEL:
                    inStroke = false;
                    curSamples.clear();
                    break;
                case RecordType::STROKE_END:
                    if (inStroke && curEligible && !curSamples.empty()) {
                        const float widthPx = std::max(0.5f, curBegin.params.baseRadius * 2.0f);
                        const VectorPath base = fitSamplesToVectorPath(
                            curSamples, curBegin.color | 0xFF000000u, widthPx, curBegin.opacity, false);
                        if (!base.nodes.empty()) {
                            const int branches = symBranchCountLocal(curBegin.symmetryMode, curBegin.symmetryRadialCount);
                            auto& dst = journalPathsByLayer[curBegin.layerId];
                            for (int b = 0; b < branches; ++b) {
                                dst.push_back(transformVectorPathSym(base, curBegin.symmetryMode,
                                                                     curBegin.symmetryCx, curBegin.symmetryCy,
                                                                     curBegin.symmetryRadialCount, b));
                            }
                        }
                    }
                    inStroke = false;
                    curSamples.clear();
                    break;
                case RecordType::UNDO:
                case RecordType::REDO:
                case RecordType::SELECTIVE_UNDO:
                case RecordType::CANVAS_OP:
                case RecordType::TRANSFORM:
                case RecordType::TRANSFORM_MESH:
                case RecordType::LIQUIFY:
                case RecordType::SELECTION_TO_LAYER:
                    // Opérations non triviales : repli sûr vers PNG pour tous les calques pixels.
                    for (const LayerState& l : layers_) {
                        if (!l.isGroup() && !l.isVector()) taintedLayers.insert(l.id);
                    }
                    break;
                case RecordType::FILL: {
                    FillPayload fp{};
                    if (decodeFill(rec.payload, fp)) taintedLayers.insert(fp.layerId);
                    break;
                }
                case RecordType::ADJUST_COLOR: {
                    AdjustColorRecord ac{};
                    if (decodeAdjustColor(rec.payload, ac)) taintedLayers.insert(ac.layerId);
                    break;
                }
                case RecordType::ADJUST_V2: {
                    AdjustV2Record av{};
                    if (decodeAdjustV2(rec.payload, av)) taintedLayers.insert(av.layerId);
                    break;
                }
                case RecordType::GRADIENT: {
                    GradientRecord gr{};
                    if (decodeGradient(rec.payload, gr)) taintedLayers.insert(gr.layerId);
                    break;
                }
                case RecordType::PATTERN: {
                    PatternRecord pr{};
                    if (decodePattern(rec.payload, pr)) taintedLayers.insert(pr.layerId);
                    break;
                }
                case RecordType::TEXT: {
                    TextRecord tr{};
                    if (decodeText(rec.payload, tr)) taintedLayers.insert(tr.layerId);
                    break;
                }
                case RecordType::SELECTION_ERASE: {
                    SelectionEraseRecord ser{};
                    if (decodeSelectionErase(rec.payload, ser)) taintedLayers.insert(ser.layerId);
                    break;
                }
                case RecordType::LAYER_OP: {
                    LayerOpPayload op{};
                    if (decodeLayerOp(rec.payload, op)) {
                        switch (op.op) {
                        case LayerOpKind::Remove:
                        case LayerOpKind::MaskAdd:
                        case LayerOpKind::MaskRemove:
                        case LayerOpKind::MaskInvert:
                        case LayerOpKind::MaskEnable:
                            journalPathsByLayer.erase(op.layerId);
                            taintedLayers.insert(op.layerId);
                            break;
                        case LayerOpKind::SetProps:
                            // Verrou de transparence : les traits suivants ne débordent pas, un <path> si.
                            if (op.alphaLock) taintedLayers.insert(op.layerId);
                            break;
                        case LayerOpKind::GroupFlatten:
                            taintedLayers.insert(op.newLayerId);
                            break;
                        case LayerOpKind::Duplicate:
                            for (const std::uint32_t nid : op.ids) {
                                taintedLayers.insert(nid);
                            }
                            break;
                        default:
                            break;
                        }
                    }
                    break;
                }
                case RecordType::LAYER_EXTRA: {
                    LayerExtraRecord ler{};
                    if (decodeLayerExtra(rec.payload, ler)) {
                        if (ler.op == 1u || ler.op == 7u) {
                            // Fusion vers le bas : l'enregistrement ne nomme pas la cible, qui reçoit des pixels.
                            for (const LayerState& l : layers_) {
                                if (!l.isGroup() && !l.isVector()) taintedLayers.insert(l.id);
                            }
                        } else if (ler.op == 2u) {
                            journalPathsByLayer.erase(ler.layerId);
                            taintedLayers.erase(ler.layerId);
                        } else {
                            journalPathsByLayer.erase(ler.layerId);
                            taintedLayers.insert(ler.layerId);
                        }
                    }
                    break;
                }
                case RecordType::FORK_LAYER: {
                    ForkLayerRecord flr{};
                    if (decodeForkLayer(rec.payload, flr)) {
                        taintedLayers.insert(flr.newLayerId);
                    }
                    break;
                }
                case RecordType::TEXT_LAYER: {
                    TextLayerRecord tlr{};
                    if (decodeTextLayer(rec.payload, tlr)) {
                        taintedLayers.insert(tlr.layerId);
                    }
                    break;
                }
                case RecordType::ADJUST_LAYER: {
                    AdjustLayerRecord alr{};
                    if (decodeAdjustLayer(rec.payload, alr)) {
                        taintedLayers.insert(alr.layerId);
                    }
                    break;
                }
                case RecordType::VECTOR_OP: {
                    VectorOpRecord vor{};
                    // Calque vectoriel rastérisé : les chemins ajoutés ne sont pas des traits du journal.
                    if (decodeVectorOp(rec.payload, vor) && vor.op == 6u) taintedLayers.insert(vor.layerId);
                    break;
                }
                case RecordType::IMPORT:
                    for (const LayerState& l : layers_) {
                        if (!l.isGroup() && !l.isVector()) taintedLayers.insert(l.id);
                    }
                    break;
                default:
                    break;
                }
            }
        }
    }

    std::vector<formats::SvgExportNode> exportNodes;
    exportNodes.reserve(layers_.size());
    for (const LayerState& layer : layers_) {
        formats::SvgExportNode node;
        node.id = static_cast<int>(layer.id);
        node.kind = static_cast<int>(layer.kind);
        node.parentId = static_cast<int>(layer.parent_id);
        node.visible = layer.visible;
        node.opacity = layer.opacity;
        node.blendMode = layer.blend_mode;
        node.name = layer.name;
        // Masque actif : seul le repli PNG sait cacher ce que le masque cache.
        const bool maskedRaster = embedRaster && !layer.isGroup() && hasActiveMask(layer);
        if (!maskedRaster && layer.isVector() && layer.has_vector) {
            node.hasVector = true;
            node.vectorData = layer.vector_data;
        } else if (!maskedRaster && layer.has_text) {
            node.hasText = true;
            node.text = formats::SvgTextElement{
                layer.text.x, layer.text.y, layer.text.font_px, layer.text.angle_deg,
                layer.text.argb, layer.text.align, layer.text.utf8_text,
            };
        } else if (!layer.isGroup()) {
            const auto jit = journalPathsByLayer.find(layer.id);
            if (!maskedRaster && !layer.requiresRasterProjection() && vectorizeJournal &&
                taintedLayers.count(layer.id) == 0u &&
                jit != journalPathsByLayer.end() && !jit->second.empty() &&
                pathsCoverLayerPixels(layer.id, jit->second)) {
                node.hasJournalPaths = true;
                node.journalPaths = jit->second;
            } else if (embedRaster) {
                const std::uint16_t lid = static_cast<std::uint16_t>(layer.id);
                const auto projection = exportProjection(&layer);
                // Le SVG n'a pas d'écrêtage : le repli PNG le cuit dans les pixels, comme l'ORA.
                int baseIdx = findClipBaseIndex(static_cast<int>(&layer - layers_.data()));
                const LayerState* base = baseIdx < 0 ? nullptr : &layers_[static_cast<std::size_t>(baseIdx)];
                node.fetchRasterPng = [this, lid, projection, base, baseIdx](formats::SvgRasterImage& outImg) -> bool {
                    int minTx = static_cast<int>(tilesX_), maxTx = -1;
                    int minTy = static_cast<int>(tilesY_), maxTy = -1;
                    for (int ty = 0; ty < static_cast<int>(tilesY_); ++ty) {
                        for (int tx = 0; tx < static_cast<int>(tilesX_); ++tx) {
                            const TileKey key = makeTileKey(lid, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                            if (tileStore_->state(key) != TileState::Empty) {
                                minTx = std::min(minTx, tx); maxTx = std::max(maxTx, tx);
                                minTy = std::min(minTy, ty); maxTy = std::max(maxTy, ty);
                            }
                        }
                    }
                    if (projection) {
                        minTx = 0;
                        minTy = 0;
                        maxTx = static_cast<int>(tilesX_) - 1;
                        maxTy = static_cast<int>(tilesY_) - 1;
                    }
                    if (maxTx < minTx || maxTy < minTy) return false;
                    const int ox = minTx * kTile;
                    const int oy = minTy * kTile;
                    const int w = std::min(static_cast<int>(cfg_.canvas_w), (maxTx + 1) * kTile) - ox;
                    const int h = std::min(static_cast<int>(cfg_.canvas_h), (maxTy + 1) * kTile) - oy;
                    if (w <= 0 || h <= 0) return false;
                    formats::MemoryByteSink mem;
                    formats::PngStreamWriter writer;
                    if (!writer.begin(w, h, mem, true).ok) return false;
                    std::vector<std::uint8_t> row(static_cast<std::size_t>(w) * 4u);
                    // Une rangée de tuiles préparée à la fois : projeter ou décompresser par ligne coûterait 256 fois plus.
                    const int columns = maxTx - minTx + 1;
                    std::vector<std::uint8_t> band(static_cast<std::size_t>(columns) * kTileBytes);
                    std::vector<std::uint8_t> clipTile(base != nullptr ? kTileBytes : 0u);
                    int bandTy = -1;
                    const auto readTile = [this](const LayerState* node, std::uint16_t id, int tx, int ty,
                                                 const std::function<void(int, int, std::uint8_t*)>& project,
                                                 std::uint8_t* out) {
                        if (project) {
                            project(tx, ty, out);
                            return;
                        }
                        const TileKey key = makeTileKey(id, static_cast<std::uint16_t>(tx), static_cast<std::uint16_t>(ty));
                        if ((node != nullptr && !node->visible) || tileStore_->state(key) == TileState::Empty) {
                            std::memset(out, 0, kTileBytes);
                            return;
                        }
                        tileStore_->read(key, out);
                        applyLayerMask(key, out);
                    };
                    // Base groupe isolé : sa forme est le contenu composé du sous-arbre, comme à l'écran.
                    std::function<void(int, int, std::uint8_t*)> baseProjection = exportProjection(base);
                    std::vector<std::uint8_t> groupLayer, groupClip;
                    if (base != nullptr && base->isGroup()) {
                        groupLayer.resize(kTileBytes);
                        groupClip.resize(kTileBytes);
                        baseProjection = [&](int tx, int ty, std::uint8_t* out) {
                            ComposeJob job{tx, ty, 0, kTileBytes, 0, static_cast<int>(layers_.size()), false,
                                           groupLayer.data(), groupClip.data(), false};
                            composeGroupContent(job, baseIdx, out);
                        };
                    }
                    for (int y = 0; y < h; ++y) {
                        const int ty = (oy + y) / kTile;
                        const int ly = (oy + y) % kTile;
                        if (ty != bandTy) {
                            bandTy = ty;
                            for (int tx = minTx; tx <= maxTx; ++tx) {
                                std::uint8_t* out = band.data() + static_cast<std::size_t>(tx - minTx) * kTileBytes;
                                readTile(nullptr, lid, tx, ty, projection, out);
                                if (base == nullptr) continue;
                                readTile(base, static_cast<std::uint16_t>(base->id), tx, ty,
                                         base->visible ? baseProjection : std::function<void(int, int, std::uint8_t*)>{},
                                         clipTile.data());
                                for (std::size_t i = 0; i < kTileBytes; i += 4u) {
                                    for (std::size_t c = 0; c < 4u; ++c) {
                                        out[i + c] = pixel_math::mul255(out[i + c], clipTile[i + 3u]);
                                    }
                                }
                            }
                        }
                        for (int tx = minTx; tx <= maxTx; ++tx) {
                            const int copyX0 = std::max(0, tx * kTile - ox);
                            const int copyW = std::min(kTile, w - copyX0);
                            if (copyW <= 0) continue;
                            const std::uint8_t* srcRow = band.data() + static_cast<std::size_t>(tx - minTx) * kTileBytes +
                                                         static_cast<std::size_t>(ly) * static_cast<std::size_t>(kTile) * 4u;
                            std::uint8_t* dstRow = row.data() + static_cast<std::size_t>(copyX0) * 4u;
                            for (int i = 0; i < copyW; ++i) {
                                formats::premulToStraight(srcRow + static_cast<std::size_t>(i) * 4u,
                                                          dstRow + static_cast<std::size_t>(i) * 4u);
                            }
                        }
                        if (!writer.writeRow(row.data()).ok) return false;
                    }
                    if (!writer.finish().ok) return false;
                    outImg.x = ox;
                    outImg.y = oy;
                    outImg.width = w;
                    outImg.height = h;
                    outImg.pngBytes = std::move(mem.mutableData());
                    return true;
                };
            }
        }
        exportNodes.push_back(std::move(node));
    }

    formats::SvgExportOptions opts;
    opts.width = static_cast<int>(cfg_.canvas_w);
    opts.height = static_cast<int>(cfg_.canvas_h);
    opts.withPaper = withPaper;
    opts.paperArgb = presentOptions_.paperColor;
    opts.embedRaster = embedRaster;

    formats::FileByteSink sink(path);
    if (!sink.isOpen()) return ES_ERR_IO;
    const formats::FormatStatus st = formats::writeSvgDocument(sink, opts, exportNodes);
    if (!st.ok) return formatErrorToEsVec(st.error);
    return sink.close() ? ES_OK : ES_ERR_IO;
}

// --- Import SVG ---

int Engine::importSvgLayer(const char* path) {
    if (const int state = checkGroupOpState(); state != ES_OK) return state;
    if (path == nullptr || path[0] == '\0') return ES_ERR_ARGUMENT;
    if (pixelLayerCount() >= static_cast<int>(limits_.max_layers)) return ES_ERR_LIMIT;
    if (nextLayerId_ > 0xFFFEu) return ES_ERR_MEMORY;

    formats::SvgImportResult parsed;
    const formats::FormatStatus st = formats::importSvgFile(
        path, static_cast<int>(cfg_.canvas_w), static_cast<int>(cfg_.canvas_h), parsed);
    if (!st.ok) return formatErrorToEsVec(st.error);

    VectorOpRecord rec{};
    rec.op = 7u;
    rec.layerId = nextLayerId_;
    rec.parentId = 0u;
    rec.indexInParent = -1;
    rec.layerData.paths = std::move(parsed.paths);
    rec.layerData.next_path_id = static_cast<std::uint32_t>(rec.layerData.paths.size() + 1u);

    flushAndCollectReadbacks();
    std::uint64_t seq = 0;
    const int jrc = appendJournal(RecordType::VECTOR_OP, encodeVectorOp(rec), &seq);
    if (jrc != ES_OK) return jrc;
    const int rc = executeVectorOp(rec, true, backendReady());
    if (rc != ES_OK) return rc;
    lastCompletedSeq_ = seq;
    return static_cast<int>(rec.layerId);
}

int Engine::importSvgDocument(const char* srcPath, const char* destDir, int canvasMaxSide) {
    if (srcPath == nullptr || destDir == nullptr || canvasMaxSide <= 0) return ES_ERR_ARGUMENT;
    formats::SvgImportResult peek;
    const formats::FormatStatus peekSt = formats::importSvgFile(srcPath, 0, 0, peek);
    if (!peekSt.ok) return formatErrorToEsVec(peekSt.error);

    const float vbW = peek.viewBoxWidth > 1.0f ? peek.viewBoxWidth : static_cast<float>(canvasMaxSide);
    const float vbH = peek.viewBoxHeight > 1.0f ? peek.viewBoxHeight : static_cast<float>(canvasMaxSide);
    const float scale = std::min(1.0f, static_cast<float>(canvasMaxSide) / std::max(vbW, vbH));
    const int cw = std::clamp(static_cast<int>(std::round(vbW * scale)), 64, std::min(canvasMaxSide, 4096));
    const int ch = std::clamp(static_cast<int>(std::round(vbH * scale)), 64, std::min(canvasMaxSide, 4096));

    es_config cfg{};
    cfg.budget_bytes = 64u * 1024u * 1024u;
    cfg.canvas_w = static_cast<std::uint32_t>(cw);
    cfg.canvas_h = static_cast<std::uint32_t>(ch);
    cfg.dp_per_px = 1.0f;

    CpuRenderBackend cpu;
    Engine eng(cfg, &cpu);
    int rc = eng.openDocument(destDir);
    if (rc != ES_OK) return rc;
    const int firstId = eng.layerCount() > 0 ? static_cast<int>(eng.layers().front().id) : -1;
    const int vecId = eng.importSvgLayer(srcPath);
    if (vecId < 0) {
        eng.closeDocument();
        return vecId;
    }
    if (firstId > 0 && firstId != vecId) {
        eng.removeLayer(firstId);
    }
    rc = eng.checkpoint();
    eng.closeDocument();
    return rc;
}

} // namespace esquisse
