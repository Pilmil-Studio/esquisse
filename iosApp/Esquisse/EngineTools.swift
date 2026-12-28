import CoreGraphics
import EsquisseEngine
import Foundation

/// Appels à l'API C des outils de l'écran de dessin. Sans UIKit ni état : chaque fonction agit sur un moteur dont le
/// document est ouvert, sur le thread de ce moteur.
enum EngineTools {
    // MARK: - Pipette et remplissage

    /// Couleur affichée (calques visibles et papier) au point de toile, en 0xAARRGGBB.
    static func pickColor(_ engine: OpaquePointer, at point: CGPoint) -> UInt32? {
        var argb: UInt32 = 0
        guard es_pick_color(engine, Float(point.x), Float(point.y), &argb) == 0 else { return nil }
        return argb
    }

    static func fill(_ engine: OpaquePointer, at point: CGPoint, argb: UInt32, options: FillOptions) -> Bool {
        es_fill(
            engine, Float(point.x), Float(point.y), argb,
            options.tolerance, Int32(options.gapPx), options.referenceAll ? 1 : 0
        ) == 0
    }

    // MARK: - Sélection

    static func selectPolygon(_ engine: OpaquePointer, points: [CGPoint], mode: SelectionMode) -> Bool {
        guard points.count >= 3 else { return false }
        var xy: [Float] = []
        xy.reserveCapacity(points.count * 2)
        for p in points {
            xy.append(Float(p.x))
            xy.append(Float(p.y))
        }
        return xy.withUnsafeBufferPointer {
            es_selection_lasso(engine, $0.baseAddress, Int32(points.count), mode.rawValue)
        } == 0
    }

    static func rectangle(from a: CGPoint, to b: CGPoint) -> [CGPoint] {
        [a, CGPoint(x: b.x, y: a.y), b, CGPoint(x: a.x, y: b.y)]
    }

    static func selectWand(_ engine: OpaquePointer, at point: CGPoint, options: FillOptions, mode: SelectionMode) -> Bool {
        es_selection_magic_wand(
            engine, Float(point.x), Float(point.y), options.tolerance, Int32(options.gapPx),
            options.referenceAll ? 1 : 0, mode.rawValue
        ) == 0
    }

    static func selectionBounds(_ engine: OpaquePointer) -> CGRect? {
        var box: [Float] = [0, 0, 0, 0]
        let rc = box.withUnsafeMutableBufferPointer { es_selection_bounds(engine, $0.baseAddress) }
        guard rc == 1 else { return nil }
        return CGRect(x: CGFloat(box[0]), y: CGFloat(box[1]), width: CGFloat(box[2]), height: CGFloat(box[3]))
    }

    // MARK: - Symétrie

    static func setSymmetry(_ engine: OpaquePointer, _ symmetry: Symmetry, canvasWidth: Int, canvasHeight: Int) -> Bool {
        es_set_symmetry(
            engine, symmetry.mode.rawValue, Float(canvasWidth) / 2, Float(canvasHeight) / 2,
            Int32(min(16, max(2, symmetry.radialCount)))
        ) == 0
    }

    // MARK: - Document

    static func applyPaper(_ engine: OpaquePointer, _ paper: PaperSettings) -> Bool {
        es_set_present_options(
            engine, paper.colorArgb, paper.grain, paper.grayscale ? 1 : 0,
            Int32(clamping: paper.gridType), 64, 0x3314_1413
        ) == 0
    }

    // MARK: - Variantes

    /// Écrit dans `dir` le document tel qu'à l'étape `step` de l'historique.
    static func fork(_ engine: OpaquePointer, step: Int, into dir: URL) -> Bool {
        _ = es_doc_checkpoint(engine)
        return dir.path.withCString { es_history_fork(engine, Int32(step), $0) } >= 0
    }

    // MARK: - Brosse

    /// Début de trait avec des réglages de brosse. Les valeurs négatives gardent le preset du moteur.
    static func strokeBegin(
        _ engine: OpaquePointer,
        brush: Int32,
        radius: Float,
        argb: UInt32,
        opacity: Float,
        seed: UInt64,
        screenToCanvas: UnsafePointer<Float>,
        first: inout es_raw_sample,
        tuning: BrushTuning
    ) -> Int32 {
        if tuning.isDefault {
            return es_stroke_begin(engine, brush, radius, argb, opacity, seed, screenToCanvas, &first)
        }
        var overrides = es_brush_overrides(
            grain_strength: tuning.grain ?? -1,
            hardness: tuning.hardness ?? -1,
            speed_sensitivity: -1,
            start_style: -1,
            end_style: -1,
            scatter: tuning.scatter ?? -1,
            tilt_response: -1,
            fixed_aspect: -1,
            tip_shape: -1,
            wetness: -1
        )
        var dynamics = es_brush_dynamics()
        dynamics.struct_size = UInt32(MemoryLayout<es_brush_dynamics>.stride)
        dynamics.spacing_ratio = tuning.spacing ?? -1
        dynamics.angle_jitter = -1
        dynamics.dwell_boost = -1
        dynamics.grain_anchor = -1
        dynamics.dual_tip_shape = -1
        dynamics.dual_tip_scale = 1
        dynamics.pressure_gamma = 1
        dynamics.bitmap_tip_id = -1
        return es_stroke_begin_dynamics(
            engine, brush, radius, argb, opacity, seed, screenToCanvas, &first, &overrides, 0, &dynamics
        )
    }

    // MARK: - Calques, groupes, masques

    /// Calques et groupes, du bas vers le haut.
    static func nodes(_ engine: OpaquePointer) -> [LayerNode] {
        let count = es_node_count(engine)
        guard count > 0 else { return [] }
        var result: [LayerNode] = []
        result.reserveCapacity(Int(count))
        for index in 0..<count {
            var info = es_node_info()
            info.struct_size = UInt32(MemoryLayout<es_node_info>.stride)
            guard es_node_get(engine, index, &info) == 0 else { continue }
            result.append(
                LayerNode(
                    id: info.id,
                    parentId: info.parent_id,
                    isGroup: info.kind == 1,
                    depth: Int(info.kind == 1 ? max(0, info.depth - 1) : info.depth),
                    name: cString(info.name),
                    opacity: info.opacity,
                    blendMode: info.blend_mode,
                    visible: info.visible != 0,
                    alphaLock: info.alpha_lock != 0,
                    clip: info.clip != 0,
                    hasMask: info.has_mask != 0,
                    maskEnabled: info.mask_enabled != 0,
                    isVector: info.kind == 3
                )
            )
        }
        return result
    }

    static func setProps(_ engine: OpaquePointer, _ node: LayerNode) -> Bool {
        es_layer_set_props(
            engine, node.id, node.opacity, node.blendMode,
            node.visible ? 1 : 0, node.alphaLock ? 1 : 0, node.clip ? 1 : 0
        ) == 0
    }

    /// Monte (`+1`) ou descend (`-1`) le nœud parmi ses frères.
    static func moveNode(_ engine: OpaquePointer, id: Int32, by delta: Int) -> Bool {
        let all = nodes(engine)
        guard let node = all.first(where: { $0.id == id }) else { return false }
        let siblings = all.filter { $0.parentId == node.parentId }
        guard let rank = siblings.firstIndex(where: { $0.id == id }),
              siblings.indices.contains(rank + delta) else { return false }
        return es_layer_move(engine, id, Int32(rank + delta)) == 0
    }

    // MARK: - Texte

    /// Calques texte du document, du bas vers le haut.
    static func textLayers(_ engine: OpaquePointer) -> [TextLayer] {
        nodes(engine).filter { !$0.isGroup }.compactMap { textLayer(engine, id: $0.id) }
    }

    static func textLayer(_ engine: OpaquePointer, id: Int32) -> TextLayer? {
        var info = es_text_layer_info()
        info.struct_size = UInt32(MemoryLayout<es_text_layer_info>.stride)
        guard es_text_layer_get(engine, id, &info) == 0 else { return nil }
        return TextLayer(
            id: id,
            text: cString(info.utf8_text),
            fontId: cString(info.font_id),
            fontPx: info.font_px,
            origin: CGPoint(x: CGFloat(info.x), y: CGFloat(info.y)),
            argb: info.argb,
            align: Int(info.align),
            angleDeg: info.angle_deg
        )
    }

    /// Ajoute (`layer.id == 0`) ou modifie un calque texte. La police est d'abord copiée dans `fonts/` du document,
    /// où le moteur la relit à chaque rendu (même convention qu'Android). Renvoie l'id du calque.
    static func saveText(_ engine: OpaquePointer, _ layer: TextLayer, documentDir: String, fontSource: URL) -> Int32? {
        let fonts = URL(fileURLWithPath: documentDir, isDirectory: true)
            .appendingPathComponent("fonts", isDirectory: true)
        let target = fonts.appendingPathComponent(layer.fontId)
        if !FileManager.default.fileExists(atPath: target.path) {
            do {
                try FileManager.default.createDirectory(at: fonts, withIntermediateDirectories: true)
                try FileManager.default.copyItem(at: fontSource, to: target)
            } catch {
                return nil
            }
        }
        var info = es_text_layer_info()
        info.struct_size = UInt32(MemoryLayout<es_text_layer_info>.stride)
        info.x = Float(layer.origin.x)
        info.y = Float(layer.origin.y)
        info.font_px = layer.fontPx
        info.angle_deg = layer.angleDeg
        info.argb = layer.argb
        info.align = Int32(layer.align)
        guard setCString(layer.fontId, into: &info.font_id), setCString(layer.text, into: &info.utf8_text) else {
            return nil
        }
        if layer.id == 0 {
            let id = es_text_layer_add(engine, 0, -1, &info)
            return id > 0 ? id : nil
        }
        return es_text_layer_update(engine, layer.id, &info) == 0 ? layer.id : nil
    }

    /// Recopie les polices livrées dans `fonts/` du document : le coffre ne les emporte pas, et le moteur efface
    /// au rejeu un texte dont la police manque. À appeler avant d'ouvrir le document.
    static func installFonts(documentDir: String, from source: URL? = EngineTools.bundledFontsURL) {
        let manager = FileManager.default
        guard !documentDir.isEmpty, let source,
              let names = try? manager.contentsOfDirectory(atPath: source.path) else { return }
        let fonts = URL(fileURLWithPath: documentDir, isDirectory: true)
            .appendingPathComponent("fonts", isDirectory: true)
        try? manager.createDirectory(at: fonts, withIntermediateDirectories: true)
        for name in names where name.hasSuffix(".ttf") {
            let target = fonts.appendingPathComponent(name)
            let size = (try? manager.attributesOfItem(atPath: target.path))?[.size] as? Int ?? 0
            if size > 0 { continue }
            try? manager.removeItem(at: target)
            try? manager.copyItem(at: source.appendingPathComponent(name), to: target)
        }
    }

    static var bundledFontsURL: URL? {
        Bundle.main.resourceURL?.appendingPathComponent("fonts", isDirectory: true)
    }

    // MARK: - Chaînes C à taille fixe

    static func cString<T>(_ tuple: T) -> String {
        withUnsafeBytes(of: tuple) { bytes in
            String(decoding: bytes.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
    }

    /// Faux si la chaîne (et son zéro final) ne tient pas : rien n'est tronqué en silence.
    static func setCString<T>(_ string: String, into tuple: inout T) -> Bool {
        let utf8 = Array(string.utf8)
        return withUnsafeMutableBytes(of: &tuple) { bytes in
            guard utf8.count < bytes.count else { return false }
            bytes.copyBytes(from: utf8)
            bytes[utf8.count] = 0
            return true
        }
    }
}

struct FillOptions: Equatable {
    var tolerance: Float = 0.15
    var gapPx: Int = 2
    var referenceAll = true
}

enum SelectionMode: Int32, CaseIterable {
    case replace = 0, add = 1, subtract = 2
}

enum SymmetryMode: Int32, CaseIterable {
    case none = 0, vertical = 1, horizontal = 2, both = 3, radial = 4
}

struct Symmetry: Equatable {
    var mode: SymmetryMode = .none
    var radialCount = 6
}

/// Réglages de la feuille, rangés dans `meta.json` sous les mêmes clés qu'Android.
struct PaperSettings: Equatable {
    var colorArgb: UInt32 = 0xFFF7_F4EE
    var grain: Float = 0
    var gridType = 0
    var grayscale = false

    init(colorArgb: UInt32 = 0xFFF7_F4EE, grain: Float = 0, gridType: Int = 0, grayscale: Bool = false) {
        self.colorArgb = colorArgb
        self.grain = grain
        self.gridType = gridType
        self.grayscale = grayscale
    }

    /// Android écrit la couleur en entier signé 32 bits, les anciens feuillets iOS en positif : les deux se lisent.
    init(meta: [String: Any]) {
        if let color = (meta["paperColorArgb"] as? NSNumber)?.int64Value {
            colorArgb = UInt32(truncatingIfNeeded: color)
        }
        grain = min(1, max(0, (meta["paperGrain"] as? NSNumber)?.floatValue ?? 0))
        gridType = Self.gridType(meta["gridType"])
        grayscale = meta["grayscale"] as? Bool ?? false
    }

    /// Valeur lue sur disque ou dans un coffre : hors domaine, sa conversion en `Int32` arrêterait l'appli.
    static func gridType(_ value: Any?) -> Int {
        guard let raw = (value as? NSNumber)?.int64Value, (0...4).contains(raw) else { return 0 }
        return Int(raw)
    }

    var metaValues: [String: Any] {
        [
            "paperColorArgb": Int64(Int32(bitPattern: colorArgb)),
            "paperGrain": Double(grain),
            "gridType": gridType,
            "grayscale": grayscale,
        ]
    }
}

/// `nil` : valeur du preset de la brosse.
struct BrushTuning: Equatable, Codable {
    var hardness: Float?
    var grain: Float?
    var spacing: Float?
    var scatter: Float?

    var isDefault: Bool { self == BrushTuning() }
}

struct LayerNode: Identifiable, Equatable {
    let id: Int32
    let parentId: Int32
    let isGroup: Bool
    let depth: Int
    var name: String
    var opacity: Float
    var blendMode: Int32
    var visible: Bool
    var alphaLock: Bool
    var clip: Bool
    var hasMask: Bool
    var maskEnabled: Bool
    var isVector = false
}

struct TextLayer: Identifiable, Equatable {
    var id: Int32 = 0
    var text = ""
    var fontId = "sans.ttf"
    var fontPx: Float = 96
    var origin = CGPoint.zero
    var argb: UInt32 = 0xFF14_1413
    var align = 0
    var angleDeg: Float = 0
}

/// Brouillon et calques du panneau Texte. Les identifiants de calque ne valent que dans leur document.
struct TextEditing: Equatable {
    var draft = TextLayer()
    var layers: [TextLayer] = []
    private var documentDir: String?

    mutating func open(documentDir: String) {
        if documentDir != self.documentDir { self = TextEditing(documentDir: documentDir) }
    }

    init(documentDir: String? = nil) {
        self.documentDir = documentDir
    }

    mutating func reload(_ layers: [TextLayer]) {
        self.layers = layers
        if draft.id != 0, !layers.contains(where: { $0.id == draft.id }) { draft.id = 0 }
    }
}

/// Transformation de la sélection : échelle et rotation autour d'un pivot, puis déplacement (pixels de toile).
struct TransformState: Equatable {
    var pivot = CGPoint.zero
    var offset = CGSize.zero
    var scale: Float = 1
    var angleDeg: Float = 0
    var flipped = false

    /// {a, b, c, d, tx, ty} : x' = a·x + c·y + tx ; y' = b·x + d·y + ty.
    var matrix: [Float] {
        let t = angleDeg * .pi / 180
        let cosT = cos(t)
        let sinT = sin(t)
        let sx = flipped ? -scale : scale
        let a = cosT * sx
        let b = sinT * sx
        let c = -sinT * scale
        let d = cosT * scale
        let px = Float(pivot.x)
        let py = Float(pivot.y)
        return [
            a, b, c, d,
            px - a * px - c * py + Float(offset.width),
            py - b * px - d * py + Float(offset.height),
        ]
    }
}
