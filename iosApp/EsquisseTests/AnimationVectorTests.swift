import EsquisseEngine
import ImageIO
import XCTest

/// Animation et calques vectoriels sur un moteur sans écran.
final class AnimationVectorTests: XCTestCase {
    private var root: URL!
    private var backend: UnsafeMutableRawPointer!
    private var engine: OpaquePointer!
    private let side = 64
    private let black: UInt32 = 0xFF00_0000

    override func setUpWithError() throws {
        root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        backend = try XCTUnwrap(es_metal_backend_create(nil))
        var cfg = es_config(budget_bytes: 64 * 1024 * 1024, canvas_w: UInt32(side), canvas_h: UInt32(side), dp_per_px: 1)
        engine = try XCTUnwrap(es_engine_create(&cfg, backend))
        XCTAssertEqual(root.appendingPathComponent("doc").path.withCString { es_doc_open(engine, $0) }, 0)
        _ = EngineTools.applyPaper(engine, PaperSettings())
    }

    override func tearDownWithError() throws {
        _ = es_doc_close(engine)
        es_engine_destroy(engine)
        es_metal_backend_destroy(backend)
        try? FileManager.default.removeItem(at: root)
    }

    func testAnimationSettingsKeepAndroidKeys() {
        let settings = AnimationSettings(meta: [
            "animationMode": true, "animationFps": 40, "animationBgLayerId": 1,
            "animationHolds": ["2": 3, "x": 4, "3": 1, "4": 500],
        ])
        XCTAssertEqual(settings, AnimationSettings(active: true, fps: 24, backgroundId: 1, holds: [2: 3]))
        XCTAssertEqual(AnimationSettings(meta: settings.metaValues), settings)
        XCTAssertEqual(AnimationSettings(meta: [:]), AnimationSettings())
    }

    func testFramesAndGifExport() throws {
        XCTAssertGreaterThan(es_layer_add(engine, es_layer_count(engine)), 0)
        XCTAssertGreaterThan(es_layer_add(engine, es_layer_count(engine)), 0)
        let nodes = EngineTools.nodes(engine)
        let frames = EngineTools.frames(nodes, background: nodes[0].id)
        XCTAssertEqual(frames.map(\.id), nodes.dropFirst().map(\.id))

        XCTAssertTrue(EngineTools.setAnimation(
            engine, frame: frames[1].id, previous: frames[0].id, next: -1, background: nodes[0].id, enabled: true
        ))
        let image = try XCTUnwrap(EngineTools.frameImage(engine, frame: frames[0].id, background: -1, maxSide: 32))
        XCTAssertEqual(image.width, 32)

        let gif = root.appendingPathComponent("a.gif")
        let settings = AnimationSettings(fps: 10, backgroundId: nodes[0].id, holds: [frames[0].id: 5])
        XCTAssertTrue(EngineTools.exportGif(engine, to: gif.path, frames: frames.map(\.id), settings: settings, maxSide: 64))
        let source = try XCTUnwrap(CGImageSourceCreateWithURL(gif as CFURL, nil))
        XCTAssertEqual(CGImageSourceGetCount(source), 2)
    }

    func testDrawingLayerInsideAGroup() throws {
        let layer = try XCTUnwrap(EngineTools.nodes(engine).first).id
        let group = [layer].withUnsafeBufferPointer { es_group_wrap(engine, $0.baseAddress, 1) }
        let nodes = EngineTools.nodes(engine)
        XCTAssertEqual(EngineTools.drawingLayer(nodes, frame: group), layer)
        XCTAssertEqual(EngineTools.frames(nodes, background: -1).map(\.id), [group])
    }

    func testSimplifyKeepsCornersAndEnds() {
        let line = (0...10).map { CGPoint(x: $0, y: 0) }
        XCTAssertEqual(EngineTools.simplify(line, tolerance: 1), [CGPoint(x: 0, y: 0), CGPoint(x: 10, y: 0)])
        let corner = line + (1...10).map { CGPoint(x: 10, y: $0) }
        XCTAssertEqual(
            EngineTools.simplify(corner, tolerance: 1),
            [CGPoint(x: 0, y: 0), CGPoint(x: 10, y: 0), CGPoint(x: 10, y: 10)]
        )
        let back = [CGPoint(x: 0, y: 0), CGPoint(x: 100, y: 0), CGPoint(x: 1, y: 0)]
        XCTAssertEqual(EngineTools.simplify(back, tolerance: 2), back)
    }

    func testLayerChangeOutsideTheToolDropsThePathSelection() throws {
        let (view, tools) = try canvas()
        defer { view.retire() }
        tools.select(.vector)
        tools.addVectorLayer()
        let first = view.activeLayer
        drag(tools, from: CGPoint(x: 8, y: 32), to: CGPoint(x: 56, y: 32))
        tools.addVectorLayer()
        let second = view.activeLayer
        drag(tools, from: CGPoint(x: 8, y: 16), to: CGPoint(x: 56, y: 16))
        view.setActiveLayer(id: first)
        tools.vectorMoving = true
        drag(tools, from: CGPoint(x: 32, y: 32), to: CGPoint(x: 32, y: 32))
        XCTAssertEqual(tools.selectedPath, 0)

        // Ce que fait le panneau Calques, sans retoucher la toile.
        view.setActiveLayer(id: second)
        XCTAssertNil(tools.selectedPath)
        XCTAssertEqual(tools.vectorLayer, second)
        tools.removeSelectedPath()
        XCTAssertEqual(view.query { es_vector_path_count($0, first) }, 1)
        XCTAssertEqual(view.query { es_vector_path_count($0, second) }, 1)
    }

    func testAnimationFollowsTheActiveLayer() throws {
        let (view, tools) = try canvas()
        defer { view.retire() }
        view.addLayer()
        tools.select(.animation)
        XCTAssertEqual(tools.frames.count, 2)
        let ids = tools.frames.map(\.id)

        view.setActiveLayer(id: ids[0])
        XCTAssertEqual(tools.currentFrame, ids[0])
        view.addLayer()
        XCTAssertEqual(tools.frames.count, 3)
        XCTAssertEqual(tools.currentFrame, view.activeLayer)
        view.removeLayer(id: view.activeLayer)
        XCTAssertEqual(tools.currentFrame, view.activeLayer)
    }

    /// Toile hors fenêtre : le moteur s'ouvre à la mise en page.
    private func canvas() throws -> (MetalCanvasView, ToolModel) {
        let view = MetalCanvasView(
            frame: CGRect(x: 0, y: 0, width: side, height: side),
            documentDir: root.appendingPathComponent("toile").path,
            canvasWidth: side,
            canvasHeight: side
        )
        let tools = ToolModel()
        tools.attach(view)
        view.layoutSubviews()
        _ = try XCTUnwrap(view.query { $0 })
        return (view, tools)
    }

    private func drag(_ tools: ToolModel, from start: CGPoint, to end: CGPoint) {
        tools.handle(ToolTouch(phase: .began, canvas: start, view: start))
        tools.handle(ToolTouch(phase: .ended, canvas: end, view: end))
    }

    func testVectorPathsAreDrawnRestyledAndExported() throws {
        let layer = es_vector_layer_add(engine, 0, -1)
        XCTAssertGreaterThan(layer, 0)
        XCTAssertTrue(EngineTools.isVectorLayer(engine, id: layer))
        let path = VectorPath(
            strokeArgb: black, fillArgb: 0, width: 8, closed: false,
            nodes: [CGPoint(x: 8, y: 32), CGPoint(x: 56, y: 32)]
        )
        XCTAssertTrue(EngineTools.addPath(engine, layer: layer, path))
        XCTAssertEqual(EngineTools.path(engine, layer: layer, index: 0), path)
        XCTAssertEqual(EngineTools.pickColor(engine, at: CGPoint(x: 32, y: 32)), black)

        XCTAssertTrue(EngineTools.restylePath(engine, layer: layer, index: 0, argb: 0xFFFF_0000, width: 8))
        XCTAssertEqual(EngineTools.pickColor(engine, at: CGPoint(x: 32, y: 32)), 0xFFFF_0000)

        let svg = root.appendingPathComponent("a.svg")
        XCTAssertTrue(EngineTools.exportSvg(engine, to: svg.path))
        XCTAssertTrue(try String(contentsOf: svg, encoding: .utf8).contains("<svg"))

        XCTAssertEqual(es_vector_path_remove(engine, layer, 0), 0)
        XCTAssertEqual(es_vector_path_count(engine, layer), 0)
    }
}
