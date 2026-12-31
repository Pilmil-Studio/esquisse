import CoreGraphics
import EsquisseEngine
import Foundation

/// Animation image par image, mêmes clés de `meta.json` qu'Android. Une image est un nœud racine, hors fond partagé.
struct AnimationSettings: Equatable {
    static let fpsRange = 4...24
    static let maxHold = 120

    var active = false
    var fps = 12
    /// -1 : pas de fond partagé.
    var backgroundId: Int32 = -1
    /// Durée en pulsations des images tenues plus d'une pulsation.
    var holds: [Int32: Int] = [:]

    init(active: Bool = false, fps: Int = 12, backgroundId: Int32 = -1, holds: [Int32: Int] = [:]) {
        self.active = active
        self.fps = fps
        self.backgroundId = backgroundId
        self.holds = holds
    }

    init(meta: [String: Any]) {
        active = meta["animationMode"] as? Bool ?? false
        let storedFps = (meta["animationFps"] as? NSNumber)?.intValue ?? 12
        fps = min(Self.fpsRange.upperBound, max(Self.fpsRange.lowerBound, storedFps))
        backgroundId = (meta["animationBgLayerId"] as? NSNumber)?.int32Value ?? -1
        for (key, value) in meta["animationHolds"] as? [String: Any] ?? [:] {
            if let id = Int32(key), let ticks = (value as? NSNumber)?.intValue, (2...Self.maxHold).contains(ticks) {
                holds[id] = ticks
            }
        }
    }

    var metaValues: [String: Any] {
        [
            "animationMode": active,
            "animationFps": fps,
            "animationBgLayerId": Int(backgroundId),
            "animationHolds": Dictionary(uniqueKeysWithValues: holds.map { (String($0.key), $0.value) }),
        ]
    }

    func hold(_ id: Int32) -> Int { holds[id] ?? 1 }
}

struct VectorPath: Equatable {
    var strokeArgb: UInt32
    var fillArgb: UInt32
    var width: Float
    var closed: Bool
    var nodes: [CGPoint]
}

extension EngineTools {
    // MARK: - Animation

    static func frames(_ nodes: [LayerNode], background: Int32) -> [LayerNode] {
        nodes.filter { $0.parentId == 0 && $0.id != background && drawingLayer(nodes, frame: $0.id) != nil }
    }

    /// Calque sur lequel dessiner pour l'image `frame` : lui-même, ou dans un groupe le calque visible le plus haut.
    static func drawingLayer(_ nodes: [LayerNode], frame: Int32, active: Int32 = -1) -> Int32? {
        guard let node = nodes.first(where: { $0.id == frame }) else { return nil }
        if !node.isGroup { return frame }
        var subtree: Set<Int32> = [frame]
        // La liste va du bas vers le haut, un groupe avant ses enfants.
        for other in nodes where subtree.contains(other.parentId) {
            subtree.insert(other.id)
        }
        let leaves = nodes.filter { !$0.isGroup && subtree.contains($0.id) }
        return (leaves.first { $0.id == active } ?? leaves.last { $0.visible } ?? leaves.last)?.id
    }

    /// Nœud racine qui contient `id`, ou `id` lui-même.
    static func rootNode(_ nodes: [LayerNode], of id: Int32) -> Int32? {
        guard var node = nodes.first(where: { $0.id == id }) else { return nil }
        while node.parentId != 0, let parent = nodes.first(where: { $0.id == node.parentId }) {
            node = parent
        }
        return node.id
    }

    static func setAnimation(
        _ engine: OpaquePointer,
        frame: Int32,
        previous: Int32,
        next: Int32,
        background: Int32,
        enabled: Bool
    ) -> Bool {
        var options = es_animation_options(
            animation_mode: enabled ? 1 : 0,
            active_frame_layer: frame,
            prev_frame_layer: previous,
            next_frame_layer: next,
            onion_prev_alpha: 0.30,
            onion_next_alpha: 0.15,
            bg_layer_id: background
        )
        return es_set_animation_options(engine, &options) == 0
    }

    /// Image de l'animation avec son fond, en RGBA8, sans toucher à l'affichage.
    static func frameImage(_ engine: OpaquePointer, frame: Int32, background: Int32, maxSide: Int) -> CGImage? {
        var pixels = [UInt8](repeating: 0, count: maxSide * maxSide * 4)
        var width: Int32 = 0
        var height: Int32 = 0
        let rc = pixels.withUnsafeMutableBufferPointer {
            es_render_animation_frame(engine, frame, background, Int32(maxSide), $0.baseAddress, &width, &height)
        }
        guard rc == 0, width > 0, height > 0 else { return nil }
        let data = Data(pixels.prefix(Int(width) * Int(height) * 4))
        guard let provider = CGDataProvider(data: data as CFData) else { return nil }
        return CGImage(
            width: Int(width), height: Int(height), bitsPerComponent: 8, bitsPerPixel: 32,
            bytesPerRow: Int(width) * 4, space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.last.rawValue),
            provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent
        )
    }

    static func exportGif(
        _ engine: OpaquePointer,
        to path: String,
        frames: [Int32],
        settings: AnimationSettings,
        maxSide: Int = 720
    ) -> Bool {
        guard !frames.isEmpty else { return false }
        let holds = frames.map { Int32(settings.hold($0)) }
        return path.withCString { cPath in
            frames.withUnsafeBufferPointer { ids in
                holds.withUnsafeBufferPointer { ticks in
                    es_export_animation_gif_timed(
                        engine, cPath, Int32(maxSide), ids.baseAddress, ticks.baseAddress, Int32(ids.count),
                        settings.backgroundId, Int32(settings.fps)
                    )
                }
            }
        } == 0
    }

    // MARK: - Vectoriel

    /// Simplification de Douglas-Peucker : écart maximal `tolerance` au segment, extrémités conservées.
    static func simplify(_ points: [CGPoint], tolerance: CGFloat) -> [CGPoint] {
        guard points.count > 2, let first = points.first, let last = points.last else { return points }
        var worst: CGFloat = 0
        var index = 0
        let dx = last.x - first.x
        let dy = last.y - first.y
        let squared = dx * dx + dy * dy
        for i in 1..<(points.count - 1) {
            let p = points[i]
            // Projection bornée au segment : un retour en arrière dépasse une extrémité et doit rester.
            let t = squared > 0 ? min(1, max(0, ((p.x - first.x) * dx + (p.y - first.y) * dy) / squared)) : 0
            let distance = hypot(p.x - first.x - t * dx, p.y - first.y - t * dy)
            if distance > worst {
                worst = distance
                index = i
            }
        }
        guard worst > tolerance else { return [first, last] }
        let head = simplify(Array(points[...index]), tolerance: tolerance)
        let tail = simplify(Array(points[index...]), tolerance: tolerance)
        return head.dropLast() + tail
    }

    /// Nœuds lissés (Catmull-Rom) ; les points de contrôle sont en coordonnées de toile.
    static func smoothNodes(_ points: [CGPoint], width: Float, closed: Bool) -> [es_vector_node] {
        let count = points.count
        return points.indices.map { i in
            let p = points[i]
            let previous = i > 0 ? points[i - 1] : (closed ? points[count - 1] : p)
            let next = i < count - 1 ? points[i + 1] : (closed ? points[0] : p)
            let tx = (next.x - previous.x) / 6
            let ty = (next.y - previous.y) / 6
            return es_vector_node(
                x: Float(p.x), y: Float(p.y),
                in_x: Float(p.x - tx), in_y: Float(p.y - ty),
                out_x: Float(p.x + tx), out_y: Float(p.y + ty),
                width: width
            )
        }
    }

    static func isVectorLayer(_ engine: OpaquePointer, id: Int32) -> Bool {
        es_vector_path_count(engine, id) >= 0
    }

    static func addPath(_ engine: OpaquePointer, layer: Int32, _ path: VectorPath) -> Bool {
        guard path.nodes.count >= 2 else { return false }
        let nodes = smoothNodes(path.nodes, width: path.width, closed: path.closed)
        var header = es_vector_path_header()
        header.struct_size = UInt32(MemoryLayout<es_vector_path_header>.stride)
        header.stroke_argb = path.strokeArgb
        header.fill_argb = path.fillArgb
        header.stroke_width = path.width
        header.opacity = 1
        header.closed = path.closed ? 1 : 0
        header.node_count = Int32(nodes.count)
        return nodes.withUnsafeBufferPointer {
            es_vector_path_add(engine, layer, &header, $0.baseAddress, Int32($0.count))
        } >= 0
    }

    static func path(_ engine: OpaquePointer, layer: Int32, index: Int32) -> VectorPath? {
        guard let raw = rawPath(engine, layer: layer, index: index) else { return nil }
        let header = raw.header
        let nodes = raw.nodes
        return VectorPath(
            strokeArgb: header.stroke_argb,
            fillArgb: header.fill_argb,
            width: header.stroke_width,
            closed: header.closed != 0,
            nodes: nodes.map { CGPoint(x: CGFloat($0.x), y: CGFloat($0.y)) }
        )
    }

    /// Change couleur et épaisseur sans toucher aux nœuds (leurs points de contrôle sont conservés).
    static func restylePath(_ engine: OpaquePointer, layer: Int32, index: Int32, argb: UInt32, width: Float) -> Bool {
        guard let raw = rawPath(engine, layer: layer, index: index) else { return false }
        var header = raw.header
        var nodes = raw.nodes
        if header.stroke_argb != 0 { header.stroke_argb = argb }
        if header.fill_argb != 0 { header.fill_argb = argb }
        header.stroke_width = width
        header.variable_width = 0
        for i in nodes.indices { nodes[i].width = width }
        return nodes.withUnsafeBufferPointer {
            es_vector_path_update(engine, layer, index, &header, $0.baseAddress, Int32($0.count))
        } >= 0
    }

    static func exportSvg(_ engine: OpaquePointer, to path: String) -> Bool {
        // Avec le papier, les calques raster incorporés.
        path.withCString { es_export_svg(engine, $0, 1 | 4) } == 0
    }

    private static func rawPath(
        _ engine: OpaquePointer,
        layer: Int32,
        index: Int32
    ) -> (header: es_vector_path_header, nodes: [es_vector_node])? {
        var header = es_vector_path_header()
        header.struct_size = UInt32(MemoryLayout<es_vector_path_header>.stride)
        guard es_vector_path_get(engine, layer, index, &header, nil, 0) >= 0, header.node_count > 0 else { return nil }
        var nodes = [es_vector_node](repeating: es_vector_node(), count: Int(header.node_count))
        let rc = nodes.withUnsafeMutableBufferPointer {
            es_vector_path_get(engine, layer, index, &header, $0.baseAddress, Int32($0.count))
        }
        return rc >= 0 ? (header, nodes) : nil
    }
}
