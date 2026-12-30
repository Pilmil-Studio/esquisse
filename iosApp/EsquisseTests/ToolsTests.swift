import CoreText
import EsquisseEngine
import XCTest

/// Outils de l'écran de dessin sur un moteur sans écran, avec des images fabriquées.
final class ToolsTests: XCTestCase {
    private var root: URL!
    private var backend: UnsafeMutableRawPointer!
    private var engine: OpaquePointer!

    private let side = 64
    private let black: UInt32 = 0xFF00_0000
    private let red: UInt32 = 0xFFFF_0000
    private let paper: UInt32 = 0xFFF7_F4EE

    override func setUpWithError() throws {
        root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        backend = try XCTUnwrap(es_metal_backend_create(nil))
        var cfg = es_config(budget_bytes: 64 * 1024 * 1024, canvas_w: UInt32(side), canvas_h: UInt32(side), dp_per_px: 1)
        engine = try XCTUnwrap(es_engine_create(&cfg, backend))
        XCTAssertEqual(root.appendingPathComponent("doc").path.withCString { es_doc_open(engine, $0) }, 0)
        XCTAssertEqual(es_layer_set_active(engine, try XCTUnwrap(EngineTools.nodes(engine).last).id), 0)
    }

    override func tearDownWithError() throws {
        _ = es_doc_close(engine)
        es_engine_destroy(engine)
        es_metal_backend_destroy(backend)
        try? FileManager.default.removeItem(at: root)
    }

    /// Importe un carré noir opaque [x0, x1) × [y0, y1) en nouveau calque et le rend actif.
    @discardableResult
    private func importSquare(_ x0: Int, _ y0: Int, _ x1: Int, _ y1: Int) -> Int32 {
        var rgba = [UInt8](repeating: 0, count: side * side * 4)
        for y in y0..<y1 {
            for x in x0..<x1 {
                rgba[(y * side + x) * 4 + 3] = 255
            }
        }
        let id = rgba.withUnsafeBufferPointer { es_import_image(engine, $0.baseAddress, Int32(side), Int32(side), 0) }
        XCTAssertGreaterThan(id, 0)
        XCTAssertEqual(es_layer_set_active(engine, id), 0)
        return id
    }

    private func color(_ x: Int, _ y: Int) -> UInt32? {
        EngineTools.pickColor(engine, at: CGPoint(x: x, y: y))
    }

    func testPickColorReadsLayersAndPaper() {
        importSquare(8, 8, 24, 24)
        XCTAssertTrue(EngineTools.applyPaper(engine, PaperSettings()))
        XCTAssertEqual(color(16, 16), black)
        XCTAssertEqual(color(48, 48), paper)
    }

    func testFillWritesTheSeededRegionOnly() {
        importSquare(8, 8, 24, 24)
        _ = EngineTools.applyPaper(engine, PaperSettings())
        XCTAssertTrue(EngineTools.fill(engine, at: CGPoint(x: 16, y: 16), argb: red, options: FillOptions(gapPx: 0)))
        XCTAssertEqual(color(16, 16), red)
        XCTAssertEqual(color(48, 48), paper)
        XCTAssertEqual(es_undo(engine), 1)
        XCTAssertEqual(color(16, 16), black)
    }

    func testRectangleSelectionErasesOnlyInside() {
        importSquare(0, 0, 64, 64)
        _ = EngineTools.applyPaper(engine, PaperSettings())
        let points = EngineTools.rectangle(from: CGPoint(x: 0, y: 0), to: CGPoint(x: 32, y: 32))
        XCTAssertTrue(EngineTools.selectPolygon(engine, points: points, mode: .replace))
        XCTAssertEqual(EngineTools.selectionBounds(engine), CGRect(x: 0, y: 0, width: 32, height: 32))
        XCTAssertEqual(es_selection_erase(engine), 0)
        XCTAssertEqual(color(16, 16), paper)
        XCTAssertEqual(color(48, 48), black)
    }

    func testSelectionNeedsThreePoints() {
        XCTAssertFalse(EngineTools.selectPolygon(engine, points: [.zero, CGPoint(x: 4, y: 4)], mode: .replace))
        XCTAssertNil(EngineTools.selectionBounds(engine))
    }

    func testTransformMovesTheSelection() {
        importSquare(0, 0, 16, 16)
        _ = EngineTools.applyPaper(engine, PaperSettings())
        XCTAssertEqual(es_transform_begin(engine), 0)
        var state = TransformState(pivot: CGPoint(x: 8, y: 8))
        state.offset = CGSize(width: 32, height: 32)
        XCTAssertEqual(state.matrix.withUnsafeBufferPointer { es_transform_update(engine, $0.baseAddress) }, 0)
        XCTAssertEqual(es_transform_commit(engine), 0)
        XCTAssertEqual(color(8, 8), paper)
        XCTAssertEqual(color(40, 40), black)
    }

    func testTransformMatrixKeepsThePivot() {
        var state = TransformState(pivot: CGPoint(x: 10, y: 20), scale: 2, angleDeg: 90)
        let apply = { (m: [Float], x: Float, y: Float) in (m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5]) }
        let pivot = apply(state.matrix, 10, 20)
        XCTAssertEqual(pivot.0, 10, accuracy: 0.001)
        XCTAssertEqual(pivot.1, 20, accuracy: 0.001)
        // Un point à droite du pivot passe dessous (y vers le bas), deux fois plus loin.
        let right = apply(state.matrix, 11, 20)
        XCTAssertEqual(right.0, 10, accuracy: 0.001)
        XCTAssertEqual(right.1, 22, accuracy: 0.001)
        state = TransformState(pivot: CGPoint(x: 10, y: 20), flipped: true)
        XCTAssertEqual(apply(state.matrix, 11, 20).0, 9, accuracy: 0.001)
    }

    func testSymmetryModesAreAccepted() {
        for mode in SymmetryMode.allCases {
            XCTAssertTrue(
                EngineTools.setSymmetry(engine, Symmetry(mode: mode, radialCount: 40), canvasWidth: side, canvasHeight: side),
                "\(mode)"
            )
        }
    }

    func testStrokeWithDefaultAndCustomTuning() {
        XCTAssertEqual(es_gl_init(engine), 0)
        let identity: [Float] = [1, 0, 0, 0, 1, 0, 0, 0, 1]
        for tuning in [BrushTuning(), BrushTuning(hardness: 1, grain: 0, spacing: 0.1, scatter: 0)] {
            var first = es_raw_sample(
                sx: 8, sy: 8, t_ms: 0, pressure: 1, touch_major: -1, tilt: 0, orientation: 0
            )
            let rc = identity.withUnsafeBufferPointer {
                EngineTools.strokeBegin(
                    engine, brush: 1, radius: 4, argb: black, opacity: 1, seed: 1,
                    screenToCanvas: $0.baseAddress!, first: &first, tuning: tuning
                )
            }
            XCTAssertEqual(rc, 0)
            XCTAssertEqual(es_stroke_end(engine), 0)
        }
        es_gl_release(engine)
    }

    func testMirroredStrokePaintsBothSides() {
        XCTAssertEqual(es_gl_init(engine), 0)
        _ = EngineTools.applyPaper(engine, PaperSettings())
        XCTAssertTrue(
            EngineTools.setSymmetry(engine, Symmetry(mode: .vertical), canvasWidth: side, canvasHeight: side)
        )
        let identity: [Float] = [1, 0, 0, 0, 1, 0, 0, 0, 1]
        var first = es_raw_sample(sx: 12, sy: 32, t_ms: 0, pressure: 1, touch_major: -1, tilt: 0, orientation: 0)
        XCTAssertEqual(
            identity.withUnsafeBufferPointer {
                EngineTools.strokeBegin(
                    engine, brush: 1, radius: 6, argb: black, opacity: 1, seed: 1,
                    screenToCanvas: $0.baseAddress!, first: &first, tuning: BrushTuning()
                )
            },
            0
        )
        XCTAssertEqual(es_stroke_end(engine), 0)
        for _ in 0..<200 where es_idle(engine, 10_000) != 0 {}
        XCTAssertNotEqual(color(12, 32), paper)
        XCTAssertNotEqual(color(52, 32), paper)
        XCTAssertEqual(color(32, 8), paper)
        es_gl_release(engine)
    }

    func testForkKeepsTheStateOfAStep() throws {
        importSquare(8, 8, 24, 24)
        let step = Int(es_history_count(engine))
        importSquare(40, 40, 56, 56)
        let before = es_history_count(engine)
        let dir = root.appendingPathComponent("variante", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        XCTAssertTrue(EngineTools.fork(engine, step: step, into: dir))
        XCTAssertEqual(es_history_count(engine), before, "le document d'origine ne change pas")

        var cfg = es_config(budget_bytes: 64 * 1024 * 1024, canvas_w: UInt32(side), canvas_h: UInt32(side), dp_per_px: 1)
        let other = try XCTUnwrap(es_engine_create(&cfg, backend))
        defer { es_engine_destroy(other) }
        XCTAssertEqual(dir.path.withCString { es_doc_open(other, $0) }, 0)
        defer { _ = es_doc_close(other) }
        _ = EngineTools.applyPaper(other, PaperSettings())
        XCTAssertEqual(EngineTools.pickColor(other, at: CGPoint(x: 16, y: 16)), black, "présent à l'étape")
        XCTAssertEqual(EngineTools.pickColor(other, at: CGPoint(x: 48, y: 48)), paper, "ajouté après l'étape")
    }

    func testGroupsAndMasks() throws {
        let layer = importSquare(0, 0, 64, 64)
        _ = EngineTools.applyPaper(engine, PaperSettings())
        let group = [layer].withUnsafeBufferPointer { es_group_wrap(engine, $0.baseAddress, 1) }
        XCTAssertGreaterThan(group, 0)
        let child = try XCTUnwrap(EngineTools.nodes(engine).first { $0.id == layer })
        XCTAssertEqual(child.parentId, group)
        XCTAssertEqual(child.depth, 1)

        XCTAssertEqual(es_layer_mask_add(engine, group, 1), 0)
        XCTAssertEqual(color(16, 16), paper)
        XCTAssertEqual(es_layer_mask_invert(engine, group), 0)
        XCTAssertEqual(color(16, 16), black)
        XCTAssertEqual(es_layer_mask_remove(engine, group, 0), 0)
        XCTAssertEqual(es_group_ungroup(engine, group), 0)
        XCTAssertFalse(EngineTools.nodes(engine).contains { $0.isGroup })
    }

    func testMoveNodeAmongSiblings() throws {
        let first = importSquare(0, 0, 8, 8)
        let second = importSquare(8, 8, 16, 16)
        XCTAssertTrue(EngineTools.moveNode(engine, id: second, by: -1))
        let ids = EngineTools.nodes(engine).map(\.id)
        XCTAssertLessThan(try XCTUnwrap(ids.firstIndex(of: second)), try XCTUnwrap(ids.firstIndex(of: first)))
        XCTAssertFalse(EngineTools.moveNode(engine, id: first, by: 5))
    }

    func testTextLayerIsStoredAndEditable() throws {
        let font = URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .appendingPathComponent("../../app/src/main/assets/fonts/sans.ttf")
            .standardizedFileURL
        let dir = root.appendingPathComponent("doc").path
        var layer = TextLayer(text: "Été", fontPx: 32, origin: CGPoint(x: 2, y: 40), argb: black)
        layer.id = try XCTUnwrap(EngineTools.saveText(engine, layer, documentDir: dir, fontSource: font))
        XCTAssertEqual(EngineTools.textLayers(engine), [layer])
        layer.text = "Hiver"
        XCTAssertEqual(EngineTools.saveText(engine, layer, documentDir: dir, fontSource: font), layer.id)
        XCTAssertEqual(EngineTools.textLayer(engine, id: layer.id)?.text, "Hiver")
        XCTAssertTrue(FileManager.default.fileExists(atPath: dir + "/fonts/sans.ttf"))
    }

    private var fontsSource: URL {
        URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .appendingPathComponent("../../app/src/main/assets/fonts")
            .standardizedFileURL
    }

    private func inked(_ engine: OpaquePointer) -> Int {
        var count = 0
        for y in 0..<side {
            for x in 0..<side where EngineTools.pickColor(engine, at: CGPoint(x: x, y: y)) != paper { count += 1 }
        }
        return count
    }

    private func withEngine(_ dir: URL, _ body: (OpaquePointer) throws -> Void) throws {
        var cfg = es_config(budget_bytes: 64 * 1024 * 1024, canvas_w: UInt32(side), canvas_h: UInt32(side), dp_per_px: 1)
        let other = try XCTUnwrap(es_engine_create(&cfg, backend))
        defer { es_engine_destroy(other) }
        XCTAssertEqual(dir.path.withCString { es_doc_open(other, $0) }, 0)
        defer { _ = es_doc_close(other) }
        _ = EngineTools.applyPaper(other, PaperSettings())
        try body(other)
    }

    func testTextSurvivesVaultRestoreAndReplay() throws {
        let carnet = root.appendingPathComponent("carnet-source", isDirectory: true)
        let sheet = carnet.appendingPathComponent("feuillet-texte", isDirectory: true)
        try FileManager.default.createDirectory(at: sheet, withIntermediateDirectories: true)
        try withEngine(sheet) { engine in
            _ = es_layer_set_active(engine, try XCTUnwrap(EngineTools.nodes(engine).last).id)
            let layer = TextLayer(text: "AB", fontPx: 32, origin: CGPoint(x: 2, y: 40), argb: black)
            XCTAssertNotNil(EngineTools.saveText(
                engine, layer, documentDir: sheet.path, fontSource: fontsSource.appendingPathComponent("sans.ttf")
            ))
            XCTAssertEqual(es_doc_checkpoint(engine), 0)
        }
        let container = try CarnetVault.export(carnetDir: carnet, passphrase: "assez longue", iterations: 1_000)
        // Original retiré : un identifiant encore présent serait réattribué.
        try FileManager.default.removeItem(at: carnet)
        let id = try CarnetVault.restore(container, passphrase: "assez longue", into: root, suffix: "r")
        let restored = root.appendingPathComponent(id).appendingPathComponent("feuillet-texte")
        XCTAssertFalse(FileManager.default.fileExists(atPath: restored.appendingPathComponent("fonts/sans.ttf").path))

        EngineTools.installFonts(documentDir: restored.path, from: fontsSource)
        let replay = root.appendingPathComponent("rejeu", isDirectory: true)
        try FileManager.default.createDirectory(at: replay, withIntermediateDirectories: true)
        try withEngine(restored) { engine in
            XCTAssertGreaterThan(inked(engine), 0)
            // Nouveau rendu depuis la police : sans elle, le moteur viderait le calque.
            let id = try XCTUnwrap(EngineTools.textLayers(engine).first).id
            var info = es_text_layer_info()
            info.struct_size = UInt32(MemoryLayout<es_text_layer_info>.stride)
            XCTAssertEqual(es_text_layer_get(engine, id, &info), 0)
            XCTAssertEqual(es_text_layer_update(engine, id, &info), 0)
            XCTAssertGreaterThan(inked(engine), 0)
            XCTAssertTrue(EngineTools.fork(engine, step: Int(es_history_count(engine)), into: replay))
        }
        EngineTools.installFonts(documentDir: replay.path, from: fontsSource)
        try withEngine(replay) { XCTAssertGreaterThan(inked($0), 0) }
    }

    func testTextDraftDoesNotFollowToAnotherDocument() throws {
        let font = fontsSource.appendingPathComponent("sans.ttf")
        var editing = TextEditing()
        var ids: [Int32] = []
        for (name, content) in [("a", "Texte A"), ("b", "Texte B")] {
            let dir = root.appendingPathComponent(name, isDirectory: true)
            try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
            try withEngine(dir) { engine in
                let layer = TextLayer(text: content, fontPx: 16, origin: CGPoint(x: 2, y: 20), argb: black)
                ids.append(try XCTUnwrap(EngineTools.saveText(engine, layer, documentDir: dir.path, fontSource: font)))
                editing.open(documentDir: dir.path)
                XCTAssertEqual(editing.draft, TextLayer(), "rien du document précédent")
                XCTAssertTrue(editing.layers.isEmpty)
                editing.reload(EngineTools.textLayers(engine))
                editing.draft = try XCTUnwrap(editing.layers.first)
            }
        }
        XCTAssertEqual(ids[0], ids[1])
    }

    func testBundledPilmilFontsExist() throws {
        let folder = URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .appendingPathComponent("../Esquisse/Polices")
            .standardizedFileURL
        var names: Set<String> = []
        for file in try FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)
        where file.pathExtension == "ttf" {
            let descriptors = CTFontManagerCreateFontDescriptorsFromURL(file as CFURL) as? [CTFontDescriptor] ?? []
            for descriptor in descriptors {
                if let name = CTFontDescriptorCopyAttribute(descriptor, kCTFontNameAttribute) as? String {
                    names.insert(name)
                }
            }
        }
        XCTAssertTrue(names.isSuperset(of: PilmilFont.allNames), "\(names)")
    }

    func testTooLongTextIsRefused() {
        var buffer: (UInt8, UInt8, UInt8, UInt8) = (0, 0, 0, 0)
        XCTAssertTrue(EngineTools.setCString("abc", into: &buffer))
        XCTAssertFalse(EngineTools.setCString("abcd", into: &buffer))
    }

    func testPaperSettingsReadAndroidAndOldIosColours() {
        XCTAssertEqual(PaperSettings(meta: ["paperColorArgb": -526610]).colorArgb, 0xFFF7_F6EE)
        XCTAssertEqual(PaperSettings(meta: ["paperColorArgb": Int64(0xFFF7_F4EE)]).colorArgb, paper)
        let settings = PaperSettings(colorArgb: paper, grain: 0.5, gridType: 2, grayscale: true)
        XCTAssertEqual(PaperSettings(meta: settings.metaValues), settings)
    }
}
