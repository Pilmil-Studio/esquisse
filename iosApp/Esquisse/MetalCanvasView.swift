import UIKit
import Metal
import QuartzCore
import EsquisseEngine

/// Instantané léger d'un calque renvoyé par le moteur C++ pour l'interface Compose/Swift.
struct EngineLayerSnapshot {
    let id: Int32
    let name: String
    let opacity: Float
    let blendMode: Int32
    let visible: Bool
    let alphaLock: Bool
    let clip: Bool
}

/// Transformation de vue 2D (pan, zoom, rotation) entre pixels de toile et pixels d'écran (matrices 3×3 ligne par ligne).
struct CanvasViewTransform {
    static let minZoom: Float = 0.15
    static let maxZoom: Float = 12.0

    var panX: Float = 0
    var panY: Float = 0
    var zoom: Float = 1
    var rotationRad: Float = 0

    static func fitToScreen(
        canvasWidth: Int,
        canvasHeight: Int,
        viewWidth: Float,
        viewHeight: Float,
        marginRatio: Float = 0.92
    ) -> CanvasViewTransform {
        guard canvasWidth > 0, canvasHeight > 0, viewWidth > 0, viewHeight > 0 else {
            return CanvasViewTransform()
        }
        let zx = viewWidth * marginRatio / Float(canvasWidth)
        let zy = viewHeight * marginRatio / Float(canvasHeight)
        let z = min(max(min(zx, zy), minZoom), maxZoom)
        let px = (viewWidth - Float(canvasWidth) * z) * 0.5
        let py = (viewHeight - Float(canvasHeight) * z) * 0.5
        return CanvasViewTransform(panX: px, panY: py, zoom: z, rotationRad: 0)
    }

    func writeCanvasToScreen(_ out: inout [Float]) {
        let z = min(max(zoom, Self.minZoom), Self.maxZoom)
        let c = cos(rotationRad)
        let s = sin(rotationRad)
        out[0] = z * c
        out[1] = -z * s
        out[2] = panX
        out[3] = z * s
        out[4] = z * c
        out[5] = panY
        out[6] = 0
        out[7] = 0
        out[8] = 1
    }

    func writeScreenToCanvas(_ out: inout [Float]) {
        let z = min(max(zoom, Self.minZoom), Self.maxZoom)
        let invZ = 1.0 / z
        let c = cos(rotationRad)
        let s = sin(rotationRad)
        out[0] = c * invZ
        out[1] = s * invZ
        out[2] = -(c * panX + s * panY) * invZ
        out[3] = -s * invZ
        out[4] = c * invZ
        out[5] = -(-s * panX + c * panY) * invZ
        out[6] = 0
        out[7] = 0
        out[8] = 1
    }

    func screenToCanvas(sx: Float, sy: Float) -> (x: Float, y: Float) {
        let z = min(max(zoom, Self.minZoom), Self.maxZoom)
        let invZ = 1.0 / z
        let c = cos(rotationRad)
        let s = sin(rotationRad)
        let dx = sx - panX
        let dy = sy - panY
        return (invZ * (c * dx + s * dy), invZ * (-s * dx + c * dy))
    }

    func applyingTwoFingerGesture(
        prevMidX: Float,
        prevMidY: Float,
        midX: Float,
        midY: Float,
        scaleFactor: Float,
        deltaAngleRad: Float
    ) -> CanvasViewTransform {
        let anchor = screenToCanvas(sx: prevMidX, sy: prevMidY)
        let newZoom = min(max(min(max(zoom, Self.minZoom), Self.maxZoom) * scaleFactor, Self.minZoom), Self.maxZoom)
        let newRot = rotationRad + deltaAngleRad
        let c = cos(newRot)
        let s = sin(newRot)
        let newPanX = midX - newZoom * (c * anchor.x - s * anchor.y)
        let newPanY = midY - newZoom * (s * anchor.x + c * anchor.y)
        return CanvasViewTransform(panX: newPanX, panY: newPanY, zoom: newZoom, rotationRad: newRot)
    }
}

/// Geste d'un outil (pipette, remplissage, sélection…) : un doigt ou le stylet, en pixels de toile et en points de vue.
struct ToolTouch {
    enum Phase { case began, moved, ended, cancelled }
    let phase: Phase
    let canvas: CGPoint
    let view: CGPoint
}

/// Vue de toile Metal haute fréquence (jusqu'à 120 Hz ProMotion) avec caméra 2D complète,
/// gestes multi-touch (pan/zoom/rotation, annuler 2 doigts, rétablir 3 doigts), rejet de paume
/// et prise en charge complète de l'Apple Pencil (tap, squeeze, inclinaison, azimut, prédiction).
final class MetalCanvasView: UIView, UIPencilInteractionDelegate {
    override class var layerClass: AnyClass { CAMetalLayer.self }

    var metalLayer: CAMetalLayer {
        guard let ml = layer as? CAMetalLayer else {
            fatalError("CAMetalLayer attendu pour MetalCanvasView")
        }
        return ml
    }

    var onHistoryChanged: ((Bool, Bool) -> Void)?
    var onLayersChanged: (([EngineLayerSnapshot], Int32) -> Void)?
    var onBrushChanged: ((Int32) -> Void)?
    /// Calques ou calque actif modifiés, quelle qu'en soit l'origine (outil, panneau Calques, historique).
    var onToolLayersChanged: (() -> Void)?
    /// Annuler ou rétablir : les index désignés par les outils ne valent plus.
    var onHistoryJump: (() -> Void)?
    /// Document ouvert et rendu prêt : dossier et taille réelle de la toile (celle du fichier, pas celle demandée).
    var onDocumentReady: ((String, Int, Int) -> Void)?

    /// Non nil : un doigt ou le stylet pilote l'outil au lieu de tracer. La navigation à deux doigts reste active.
    var toolHandler: ((ToolTouch) -> Void)?
    /// Moteur prêt (ouverture ou réouverture d'un document) : réglages de session à réappliquer.
    var onEngineReady: ((OpaquePointer) -> Void)?
    /// La vue entre dans une fenêtre ou en sort : l'écran de dessin apparaît ou disparaît.
    var onVisibilityChanged: ((Bool) -> Void)?
    var brushTuning: (Int32) -> BrushTuning = { _ in BrushTuning() }
    private let toolPathLayer = CAShapeLayer()
    private var toolTouch: UITouch?

    /// Courbe de réponse à la pression, appliquée au stylet seulement.
    var pressureCurve: (Float) -> Float = { $0 }
    private var stabilization: Float = 0
    private let hoverRing = CAShapeLayer()

    private var engine: OpaquePointer?
    private var backend: UnsafeMutableRawPointer?
    private var displayLink: CADisplayLink?

    private(set) var documentDir: String
    private var canvasWidth: Int
    private var canvasHeight: Int
    private var lastDrawableSize: CGSize = .zero
    private var viewTransform = CanvasViewTransform()
    private var hasUserTransform = false
    private var backgrounded = false
    private var retired = false
    private var timelapseSession: Int?
    private var lastTimelapseSession = 0

    var isDocumentReady: Bool { engine != nil }

    private var viewCanvasToScreen: [Float] = [1, 0, 0, 0, 1, 0, 0, 0, 1]
    private var viewScreenToCanvas: [Float] = [1, 0, 0, 0, 1, 0, 0, 0, 1]

    private enum TouchSessionMode {
        case idle
        case stroke
        case tool
        case multitouch
    }

    private var touchMode: TouchSessionMode = .idle
    private var activeStrokeTouch: UITouch?
    private var activeStrokeIsPencil = false
    private var strokeStartMs: Double = 0
    private var lastSampleTimeMs: Double = -Double.infinity
    private var cancelPending = false
    private var predictedSamples: [es_raw_sample] = []

    // Suivi multi-touch (navigation + taps annuler/rétablir).
    private var trackedFingerTouches: [UITouch] = []
    private var maxPointersInGesture = 0
    private var gestureDownMs: Double = 0
    private var prevMidX: Float = 0
    private var prevMidY: Float = 0
    private var prevSpan: Float = 1
    private var prevAngle: Float = 0
    private var pinchStartSpan: Float = 1
    private var pinchMaxScaleDelta: Float = 0
    private var totalPanDistPx: Float = 0

    private var needsFrontRender = false
    private var needsFullRender = true

    private var brushId: Int32 = 0 // ES_BRUSH_PENCIL
    private var previousNonEraserBrushId: Int32 = 0
    private var baseRadius: Float = 12.0
    private var colorArgb: UInt32 = 0xFF1E1E20
    private var opacity: Float = 0.95
    private var strokeSeed: UInt64 = 1
    private var activeLayerId: Int32 = 1

    private var observers: [NSObjectProtocol] = []

    init(
        frame: CGRect = .zero,
        documentDir: String? = nil,
        canvasWidth: Int = 2048,
        canvasHeight: Int = 2048
    ) {
        self.documentDir = documentDir ?? PlatformIos.defaultDocumentDirectory()
        self.canvasWidth = max(64, canvasWidth)
        self.canvasHeight = max(64, canvasHeight)
        super.init(frame: frame)
        commonInit()
    }

    required init?(coder: NSCoder) {
        self.documentDir = PlatformIos.defaultDocumentDirectory()
        self.canvasWidth = 2048
        self.canvasHeight = 2048
        super.init(coder: coder)
        commonInit()
    }

    deinit {
        stopDisplayLink()
        observers.forEach { NotificationCenter.default.removeObserver($0) }
        observers.removeAll()
        tearDownEngine()
    }

    private func commonInit() {
        isMultipleTouchEnabled = true
        contentScaleFactor = UIScreen.main.scale

        metalLayer.pixelFormat = .bgra8Unorm
        metalLayer.framebufferOnly = false
        metalLayer.contentsScale = contentScaleFactor

        let pencilInteraction = UIPencilInteraction()
        pencilInteraction.delegate = self
        addInteraction(pencilInteraction)

        hoverRing.fillColor = nil
        hoverRing.strokeColor = UIColor(white: 0.08, alpha: 0.7).cgColor
        hoverRing.lineWidth = 1
        hoverRing.isHidden = true
        layer.addSublayer(hoverRing)
        toolPathLayer.fillColor = nil
        toolPathLayer.strokeColor = UIColor(red: 0.18, green: 0.28, blue: 0.35, alpha: 1).cgColor
        toolPathLayer.lineWidth = 1.5
        toolPathLayer.lineDashPattern = [6, 4]
        layer.addSublayer(toolPathLayer)
        addGestureRecognizer(UIHoverGestureRecognizer(target: self, action: #selector(onHover(_:))))

        let nc = NotificationCenter.default
        observers.append(
            nc.addObserver(
                forName: UIApplication.didReceiveMemoryWarningNotification,
                object: nil,
                queue: .main
            ) { [weak self] _ in
                self?.handleMemoryWarning()
            }
        )
        observers.append(
            nc.addObserver(
                forName: UIApplication.willResignActiveNotification,
                object: nil,
                queue: .main
            ) { [weak self] _ in
                self?.handleWillResignActive()
            }
        )
        observers.append(
            nc.addObserver(
                forName: UIApplication.didEnterBackgroundNotification,
                object: nil,
                queue: .main
            ) { [weak self] _ in
                self?.handleDidEnterBackground()
            }
        )
        observers.append(
            nc.addObserver(
                forName: UIApplication.didBecomeActiveNotification,
                object: nil,
                queue: .main
            ) { [weak self] _ in
                self?.handleDidBecomeActive()
            }
        )
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        let scale = window?.screen.scale ?? UIScreen.main.scale
        contentScaleFactor = scale
        metalLayer.contentsScale = scale

        let drawableW = max(1, Int((bounds.width * scale).rounded()))
        let drawableH = max(1, Int((bounds.height * scale).rounded()))
        let newDrawableSize = CGSize(width: drawableW, height: drawableH)

        if metalLayer.drawableSize != newDrawableSize {
            // Préserve tout trait actif lors d'une rotation ou d'un redimensionnement Split View.
            let prevSize = lastDrawableSize
            metalLayer.drawableSize = newDrawableSize
            lastDrawableSize = newDrawableSize
            if !hasUserTransform {
                viewTransform = CanvasViewTransform.fitToScreen(
                    canvasWidth: canvasWidth,
                    canvasHeight: canvasHeight,
                    viewWidth: Float(drawableW),
                    viewHeight: Float(drawableH)
                )
            } else if prevSize.width > 0 && prevSize.height > 0 {
                viewTransform.panX += Float(newDrawableSize.width - prevSize.width) * 0.5
                viewTransform.panY += Float(newDrawableSize.height - prevSize.height) * 0.5
            }
            syncMatrices()
            needsFullRender = true
            requestFrame()
        }

        if engine == nil, !retired, bounds.width > 0, bounds.height > 0 {
            // Convention identique à Android CanvasSurface.kt : dp_per_px = pixels par dp (= scale).
            initializeEngine(dpPerPx: Float(max(1.0, scale)))
        }
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        onVisibilityChanged?(window != nil)
        if let win = window, !retired {
            startDisplayLink(screen: win.screen)
        } else {
            stopDisplayLink()
        }
    }

    // MARK: - Cycle de vie moteur

    private func initializeEngine(dpPerPx: Float) {
        let layerPtr = Unmanaged.passUnretained(metalLayer).toOpaque()
        guard let b = es_metal_backend_create(layerPtr) else { return }
        backend = b

        var cfg = es_config(
            budget_bytes: 256 * 1024 * 1024,
            canvas_w: UInt32(canvasWidth),
            canvas_h: UInt32(canvasHeight),
            dp_per_px: dpPerPx
        )
        guard let e = es_engine_create(&cfg, b) else {
            es_metal_backend_destroy(b)
            backend = nil
            return
        }

        EngineTools.installFonts(documentDir: documentDir)
        let openRc = documentDir.withCString { cStr in
            es_doc_open(e, cStr)
        }
        guard openRc == 0, es_gl_init(e) == 0 else {
            es_doc_close(e)
            es_engine_destroy(e)
            es_metal_backend_destroy(b)
            backend = nil
            return
        }
        engine = e
        _ = es_set_stabilization(e, stabilization)
        _ = es_selection_set_veil(e, 0.3)

        var realWidth: Int32 = 0
        var realHeight: Int32 = 0
        if es_canvas_size(e, &realWidth, &realHeight) == 0 {
            canvasWidth = Int(realWidth)
            canvasHeight = Int(realHeight)
        }

        if !hasUserTransform, lastDrawableSize.width > 0, lastDrawableSize.height > 0 {
            viewTransform = CanvasViewTransform.fitToScreen(
                canvasWidth: canvasWidth,
                canvasHeight: canvasHeight,
                viewWidth: Float(lastDrawableSize.width),
                viewHeight: Float(lastDrawableSize.height)
            )
            syncMatrices()
        }

        activateTopLayer()
        onEngineReady?(e)
        notifyHistoryState()
        notifyLayersState()
        needsFullRender = true
        requestFrame()
        onDocumentReady?(documentDir, canvasWidth, canvasHeight)
    }

    /// Ferme le document d'une vue que l'interface va remplacer : un document n'est jamais ouvert par deux moteurs.
    func retire() {
        retired = true
        stopDisplayLink()
        tearDownEngine()
    }

    private func tearDownEngine() {
        timelapseSession = nil
        if let e = engine {
            if activeStrokeTouch != nil {
                _ = es_stroke_cancel(e)
                activeStrokeTouch = nil
                activeStrokeIsPencil = false
                touchMode = .idle
            }
            if es_transform_active(e) == 1 {
                _ = es_transform_cancel(e)
            }
            es_gl_release(e)
            _ = es_doc_close(e)
            es_engine_destroy(e)
            engine = nil
        }
        if let b = backend {
            es_metal_backend_destroy(b)
            backend = nil
        }
    }

    func openDocument(dir: String, widthPx: Int, heightPx: Int) {
        if activeStrokeTouch != nil {
            cancelActiveStroke()
        }
        tearDownEngine()
        documentDir = dir
        canvasWidth = max(64, widthPx)
        canvasHeight = max(64, heightPx)
        hasUserTransform = false
        let scale = window?.screen.scale ?? UIScreen.main.scale
        if bounds.width > 0 && bounds.height > 0 {
            initializeEngine(dpPerPx: Float(max(1.0, scale)))
        }
    }

    // MARK: - Boucle d'affichage (pause au repos)

    private func startDisplayLink(screen: UIScreen) {
        stopDisplayLink()
        guard let link = screen.displayLink(withTarget: self, selector: #selector(onDisplayLink(_:))) else {
            return
        }
        let maxRate = min(120.0, Float(screen.maximumFramesPerSecond))
        link.preferredFrameRateRange = CAFrameRateRange(
            minimum: min(60.0, maxRate),
            maximum: maxRate,
            preferred: maxRate
        )
        link.add(to: .main, forMode: .common)
        link.isPaused = backgrounded || (!needsFullRender && !needsFrontRender)
        displayLink = link
    }

    private func stopDisplayLink() {
        displayLink?.invalidate()
        displayLink = nil
    }

    private func requestFrame() {
        if !backgrounded {
            displayLink?.isPaused = false
        }
    }

    @objc private func onDisplayLink(_ link: CADisplayLink) {
        guard let e = engine, !backgrounded else {
            link.isPaused = true
            return
        }

        if needsFullRender {
            needsFullRender = false
            needsFrontRender = false
            syncMatrices()
            viewCanvasToScreen.withUnsafeBufferPointer { mat in
                es_render_full(e, mat.baseAddress)
            }
        } else if needsFrontRender {
            needsFrontRender = false
            syncMatrices()
            var tip: [Float] = [0, 0]
            viewCanvasToScreen.withUnsafeBufferPointer { mat in
                predictedSamples.withUnsafeBufferPointer { pred in
                    _ = es_render_front_with_tip(
                        e,
                        mat.baseAddress,
                        pred.baseAddress,
                        Int32(pred.count),
                        &tip
                    )
                }
            }
        }

        // Travail de fond incrémental au repos : pause le CADisplayLink dès qu'il n'y a plus rien à faire.
        var moreIdleWork = false
        if activeStrokeTouch == nil && !needsFullRender && !needsFrontRender {
            moreIdleWork = es_idle(e, 2000) > 0
        }
        if !needsFullRender && !needsFrontRender && activeStrokeTouch == nil && !moreIdleWork {
            link.isPaused = true
        }
    }

    private func syncMatrices() {
        viewTransform.writeCanvasToScreen(&viewCanvasToScreen)
        viewTransform.writeScreenToCanvas(&viewScreenToCanvas)
    }

    // MARK: - Mémoire & cycle de vie système

    func handleMemoryWarning() {
        guard let e = engine else { return }
        es_trim(e, 2)
        if let b = backend {
            es_metal_backend_release_memory(b)
        }
        needsFullRender = true
        requestFrame()
    }

    private func handleWillResignActive() {
        checkpointDocument()
    }

    private func handleDidEnterBackground() {
        backgrounded = true
        displayLink?.isPaused = true
        if activeStrokeTouch != nil {
            cancelActiveStroke()
        }
        checkpointDocument()
    }

    private func handleDidBecomeActive() {
        backgrounded = false
        needsFullRender = true
        requestFrame()
    }

    func checkpointDocument() {
        guard let e = engine else { return }
        _ = es_doc_checkpoint(e)
    }

    // MARK: - Commandes d'outils & calques pour l'interface

    func setBrush(id: Int32, radiusPx: Float, opacity: Float, colorArgb: Int32) {
        self.brushId = id
        if id != 3 && id != 15 { // hors gomme / mie de pain
            self.previousNonEraserBrushId = id
        }
        self.baseRadius = max(1.0, radiusPx)
        self.opacity = min(1.0, max(0.01, opacity))
        self.colorArgb = UInt32(bitPattern: colorArgb)
    }

    /// 0 = trait brut, 1 = très lissé.
    func setStabilization(_ amount: Float) {
        stabilization = min(1, max(0, amount))
        if let e = engine {
            _ = es_set_stabilization(e, stabilization)
        }
    }

    // MARK: - Outils

    var documentSize: (width: Int, height: Int) { (canvasWidth, canvasHeight) }
    var currentBrush: (id: Int32, radius: Float, argb: UInt32) { (brushId, baseRadius, colorArgb) }
    var activeLayer: Int32 { activeLayerId }

    /// Exécute une opération d'outil sur le moteur, hors trait, puis rafraîchit la toile, l'historique et les calques.
    @discardableResult
    func perform<T>(_ body: (OpaquePointer) -> T) -> T? {
        guard let e = engine, activeStrokeTouch == nil else { return nil }
        let result = body(e)
        needsFullRender = true
        requestFrame()
        notifyHistoryState()
        notifyLayersState()
        return result
    }

    /// Lecture seule : ni rendu, ni notification.
    func query<T>(_ body: (OpaquePointer) -> T) -> T? {
        guard let e = engine else { return nil }
        return body(e)
    }

    /// Rend actif un calque désigné par un outil (calque ajouté, copie de sélection).
    func adoptActiveLayer(_ id: Int32) {
        guard let e = engine, es_layer_set_active(e, id) == 0 else { return }
        activeLayerId = id
        notifyLayersState()
    }

    /// Tracé provisoire d'un outil (lasso, rectangle), en points de vue.
    func showToolPath(_ points: [CGPoint], closed: Bool) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        defer { CATransaction.commit() }
        guard let first = points.first else {
            toolPathLayer.path = nil
            return
        }
        let path = UIBezierPath()
        path.move(to: first)
        points.dropFirst().forEach { path.addLine(to: $0) }
        if closed { path.close() }
        toolPathLayer.path = path.cgPath
    }

    /// Point de vue correspondant à un point de toile.
    func viewPoint(_ canvas: CGPoint) -> CGPoint {
        syncMatrices()
        let m = viewCanvasToScreen
        let x = Float(canvas.x)
        let y = Float(canvas.y)
        return CGPoint(
            x: CGFloat(m[0] * x + m[1] * y + m[2]) / contentScaleFactor,
            y: CGFloat(m[3] * x + m[4] * y + m[5]) / contentScaleFactor
        )
    }

    private func sendTool(_ phase: ToolTouch.Phase, _ touch: UITouch) {
        let pixel = touchPixelLocation(touch)
        let canvas = viewTransform.screenToCanvas(sx: pixel.x, sy: pixel.y)
        toolHandler?(
            ToolTouch(
                phase: phase,
                canvas: CGPoint(x: CGFloat(canvas.x), y: CGFloat(canvas.y)),
                view: touch.preciseLocation(in: self)
            )
        )
    }

    private func beginTool(with touch: UITouch) {
        setHoverRing(nil)
        touchMode = .tool
        toolTouch = touch
        sendTool(.began, touch)
    }

    // MARK: - Survol du stylet

    /// Cercle à la taille de la pointe sous le stylet qui survole (iPad compatibles) ou sous le pointeur.
    @objc private func onHover(_ recognizer: UIHoverGestureRecognizer) {
        guard recognizer.state == .began || recognizer.state == .changed, activeStrokeTouch == nil else {
            setHoverRing(nil)
            return
        }
        setHoverRing(recognizer.location(in: self))
    }

    private func setHoverRing(_ point: CGPoint?) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        defer { CATransaction.commit() }
        guard let point else {
            hoverRing.isHidden = true
            return
        }
        let radius = max(2, CGFloat(baseRadius * viewTransform.zoom) / contentScaleFactor)
        hoverRing.path = UIBezierPath(
            ovalIn: CGRect(x: point.x - radius, y: point.y - radius, width: radius * 2, height: radius * 2)
        ).cgPath
        hoverRing.isHidden = false
    }

    private func toggleEraser() {
        let eraserId: Int32 = 3
        if brushId == eraserId {
            brushId = previousNonEraserBrushId
        } else {
            previousNonEraserBrushId = brushId
            brushId = eraserId
        }
        onBrushChanged?(brushId)
    }

    func undo() {
        guard let e = engine, activeStrokeTouch == nil else { return }
        if es_undo(e) > 0 {
            onHistoryJump?()
            needsFullRender = true
            requestFrame()
            notifyHistoryState()
            notifyLayersState()
        }
    }

    func redo() {
        guard let e = engine, activeStrokeTouch == nil else { return }
        if es_redo(e) > 0 {
            onHistoryJump?()
            needsFullRender = true
            requestFrame()
            notifyHistoryState()
            notifyLayersState()
        }
    }

    func resetView() {
        guard lastDrawableSize.width > 0, lastDrawableSize.height > 0 else { return }
        hasUserTransform = false
        viewTransform = CanvasViewTransform.fitToScreen(
            canvasWidth: canvasWidth,
            canvasHeight: canvasHeight,
            viewWidth: Float(lastDrawableSize.width),
            viewHeight: Float(lastDrawableSize.height)
        )
        syncMatrices()
        needsFullRender = true
        requestFrame()
    }

    func addLayer() {
        guard let e = engine else { return }
        let idx = es_layer_count(e)
        let newId = es_layer_add(e, max(0, idx))
        if newId > 0 {
            activeLayerId = newId
            _ = es_layer_set_active(e, newId)
            needsFullRender = true
            requestFrame()
            notifyHistoryState()
            notifyLayersState()
        }
    }

    func removeLayer(id: Int32) {
        guard let e = engine, es_layer_count(e) > 1 else { return }
        if es_layer_remove(e, id) == 0 {
            if activeLayerId == id {
                activeLayerId = currentLayers().last?.id ?? 1
                _ = es_layer_set_active(e, activeLayerId)
            }
            needsFullRender = true
            requestFrame()
            notifyHistoryState()
            notifyLayersState()
        }
    }

    func setActiveLayer(id: Int32) {
        guard let e = engine else { return }
        if es_layer_set_active(e, id) == 0 {
            activeLayerId = id
            notifyLayersState()
        }
    }

    func setLayerVisible(id: Int32, visible: Bool) {
        guard let e = engine, let layer = currentLayers().first(where: { $0.id == id }) else { return }
        if es_layer_set_props(
            e,
            id,
            layer.opacity,
            layer.blendMode,
            visible ? 1 : 0,
            layer.alphaLock ? 1 : 0,
            layer.clip ? 1 : 0
        ) == 0 {
            needsFullRender = true
            requestFrame()
            notifyLayersState()
        }
    }

    func setLayerOpacity(id: Int32, opacity: Float) {
        guard let e = engine, let layer = currentLayers().first(where: { $0.id == id }) else { return }
        let clamped = min(1.0, max(0.0, opacity))
        if es_layer_set_props(
            e,
            id,
            clamped,
            layer.blendMode,
            layer.visible ? 1 : 0,
            layer.alphaLock ? 1 : 0,
            layer.clip ? 1 : 0
        ) == 0 {
            needsFullRender = true
            requestFrame()
            notifyLayersState()
        }
    }

    func currentLayers() -> [EngineLayerSnapshot] {
        guard let e = engine else { return [] }
        let count = es_layer_count(e)
        guard count > 0 else { return [] }
        var result: [EngineLayerSnapshot] = []
        result.reserveCapacity(Int(count))
        for i in 0..<count {
            var info = es_layer_info()
            if es_layer_get(e, i, &info) == 0 {
                var nameTuple = info.name
                let name = withUnsafePointer(to: &nameTuple) { ptr in
                    ptr.withMemoryRebound(to: CChar.self, capacity: 64) { String(cString: $0) }
                }
                result.append(
                    EngineLayerSnapshot(
                        id: info.id,
                        name: name,
                        opacity: info.opacity,
                        blendMode: info.blend_mode,
                        visible: info.visible != 0,
                        alphaLock: info.alpha_lock != 0,
                        clip: info.clip != 0
                    )
                )
            }
        }
        return result
    }

    private func notifyHistoryState() {
        guard let e = engine else {
            onHistoryChanged?(false, false)
            return
        }
        let mask = es_history_state(e)
        if mask >= 0 {
            onHistoryChanged?((mask & 1) != 0, (mask & 2) != 0)
        }
    }

    private func notifyLayersState() {
        let layers = currentLayers()
        if !layers.contains(where: { $0.id == activeLayerId }) {
            activateTopLayer()
        }
        onLayersChanged?(layers, activeLayerId)
        onToolLayersChanged?()
    }

    /// Rend actif le calque du dessus dans le moteur et dans la vue : les deux désignent toujours le même calque.
    private func activateTopLayer() {
        guard let e = engine, let top = currentLayers().last?.id, es_layer_set_active(e, top) == 0 else { return }
        activeLayerId = top
    }

    // MARK: - Exports / Importation hors ligne

    @discardableResult
    func exportPng(to path: String, withPaper: Bool = true) -> Bool {
        guard let e = engine else { return false }
        return path.withCString { es_export_png(e, $0, withPaper ? 1 : 0) == 0 }
    }

    @discardableResult
    func exportJpg(to path: String, quality: Int32 = 92) -> Bool {
        guard let e = engine else { return false }
        return path.withCString { es_export_jpg(e, $0, quality) == 0 }
    }

    @discardableResult
    func exportOra(to path: String) -> Bool {
        guard let e = engine else { return false }
        return path.withCString { es_export_ora(e, $0) == 0 }
    }

    @discardableResult
    func exportPsd(to path: String) -> Bool {
        guard let e = engine else { return false }
        return path.withCString { es_export_psd(e, $0) == 0 }
    }

    func importImageRgba(_ rgba: [UInt8], width: Int, height: Int, extractLine: Bool = false) -> Bool {
        guard let e = engine, width > 0, height > 0, rgba.count >= width * height * 4 else { return false }
        let mode: Int32 = extractLine ? 1 : 0
        let layerId = rgba.withUnsafeBufferPointer { buf in
            es_import_image(e, buf.baseAddress, Int32(width), Int32(height), mode)
        }
        guard layerId > 0 else { return false }
        activeLayerId = layerId
        _ = es_layer_set_active(e, layerId)
        needsFullRender = true
        requestFrame()
        notifyHistoryState()
        notifyLayersState()
        return true
    }

    func renderThumbnailRgba(maxSide: Int = 512) -> (width: Int, height: Int, rgba: [UInt8])? {
        guard let e = engine, maxSide > 0 else { return nil }
        var out = [UInt8](repeating: 0, count: maxSide * maxSide * 4)
        var outW: Int32 = 0
        var outH: Int32 = 0
        let rc = out.withUnsafeMutableBufferPointer { buf in
            es_render_thumbnail(e, Int32(maxSide), buf.baseAddress, &outW, &outH)
        }
        guard rc == 0, outW > 0, outH > 0 else { return nil }
        let byteCount = min(out.count, Int(outW) * Int(outH) * 4)
        return (Int(outW), Int(outH), Array(out.prefix(byteCount)))
    }

    enum TimelapseFrame {
        case frame(width: Int, height: Int)
        case end
        case failed
    }

    /// Ouvre un timelapse et rend son numéro de session, qui devient invalide dès que le document est fermé.
    func openTimelapse(maxSide: Int = 1080, strokesPerFrame: Int = 2) -> Int? {
        guard let e = engine, es_timelapse_open(e, Int32(maxSide), Int32(strokesPerFrame)) == 0 else { return nil }
        lastTimelapseSession += 1
        timelapseSession = lastTimelapseSession
        return lastTimelapseSession
    }

    /// Produit une seule image dans `buffer` (`maxSide * maxSide * 4` octets). Thread principal, celui du moteur.
    func nextTimelapseFrame(session: Int, into buffer: inout [UInt8]) -> TimelapseFrame {
        guard let e = engine, timelapseSession == session else { return .failed }
        var w: Int32 = 0
        var h: Int32 = 0
        let rc = buffer.withUnsafeMutableBufferPointer { buf in
            es_timelapse_next(e, buf.baseAddress, &w, &h)
        }
        if rc == 0 { return .end }
        guard rc == 1, w > 0, h > 0 else { return .failed }
        return .frame(width: Int(w), height: Int(h))
    }

    func closeTimelapse(session: Int) {
        guard let e = engine, timelapseSession == session else { return }
        timelapseSession = nil
        es_timelapse_close(e)
    }

    // MARK: - UIPencilInteractionDelegate

    func pencilInteractionDidTap(_ interaction: UIPencilInteraction) {
        let action = UIPencilInteraction.preferredTapAction
        if action == .switchEraser || action == .switchPrevious {
            toggleEraser()
        }
    }

    @available(iOS 17.5, *)
    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveSqueeze squeeze: UIPencilInteraction.Squeeze) {
        guard squeeze.phase == .ended else { return }
        let action = UIPencilInteraction.preferredSqueezeAction
        if action == .switchEraser || action == .switchPrevious {
            toggleEraser()
        }
    }

    // MARK: - Apple Pencil & Multi-Touch

    private func palmThresholdPx() -> CGFloat {
        // ~18 mm convertis en pixels d'écran (160 pt/in × scale).
        let ppi = 160.0 * contentScaleFactor
        return 18.0 * (ppi / 25.4)
    }

    private func isPalmTouch(_ touch: UITouch) -> Bool {
        guard touch.type == .direct, touch.majorRadius > 0 else { return false }
        return (touch.majorRadius * 2.0 * contentScaleFactor) >= palmThresholdPx()
    }

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard !backgrounded else { return }

        // Priorité absolue à l'Apple Pencil : rejette les doigts/paumes pendant un tracé stylet.
        if touchMode == .stroke {
            if activeStrokeIsPencil {
                return
            }
            if let pencil = touches.first(where: { $0.type == .pencil }) {
                cancelActiveStroke()
                beginStroke(with: pencil, event: event)
                return
            }
            for touch in touches where touch !== activeStrokeTouch {
                if !isPalmTouch(touch) {
                    trackedFingerTouches.append(touch)
                }
            }
            let totalFingers = trackedFingerTouches.count + (activeStrokeTouch != nil ? 1 : 0)
            if totalFingers >= 2 {
                if let active = activeStrokeTouch {
                    if !trackedFingerTouches.contains(active) {
                        trackedFingerTouches.insert(active, at: 0)
                    }
                    let elapsedMs = (touches.first?.timestamp ?? CACurrentMediaTime()) * 1000.0 - strokeStartMs
                    if elapsedMs <= 40.0 {
                        cancelActiveStroke()
                    } else {
                        endActiveStroke()
                    }
                }
                enterMultitouchMode(timestampSec: touches.first?.timestamp ?? CACurrentMediaTime())
            }
            return
        }

        if touchMode == .tool {
            // Un second doigt transforme le geste d'outil en navigation ; rien ne l'interrompt pendant un geste au stylet.
            let others = touches.filter { $0.type != .pencil && !isPalmTouch($0) }
            guard let current = toolTouch, current.type != .pencil, !others.isEmpty else { return }
            sendTool(.cancelled, current)
            toolTouch = nil
            trackedFingerTouches = [current] + others
            enterMultitouchMode(timestampSec: others.first?.timestamp ?? CACurrentMediaTime())
            return
        }

        if touchMode == .multitouch {
            for touch in touches where touch.type != .pencil && !isPalmTouch(touch) && !trackedFingerTouches.contains(touch) {
                trackedFingerTouches.append(touch)
            }
            maxPointersInGesture = max(maxPointersInGesture, trackedFingerTouches.count)
            if trackedFingerTouches.count >= 2 {
                updateTwoFingerBaseline()
            }
            return
        }

        // État idle : si le stylet touche en premier, démarre le trait immédiatement.
        if let pencil = touches.first(where: { $0.type == .pencil }) {
            if toolHandler != nil {
                beginTool(with: pencil)
            } else {
                beginStroke(with: pencil, event: event)
            }
            return
        }

        let validFingers = touches.filter { !isPalmTouch($0) }
        guard !validFingers.isEmpty else { return }
        if validFingers.count == 1, let single = validFingers.first {
            if toolHandler != nil {
                beginTool(with: single)
            } else {
                beginStroke(with: single, event: event)
            }
        } else {
            trackedFingerTouches = Array(validFingers)
            enterMultitouchMode(timestampSec: validFingers.first?.timestamp ?? CACurrentMediaTime())
        }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        if touchMode == .tool {
            if let current = toolTouch, touches.contains(current) {
                sendTool(.moved, current)
            }
            return
        }
        if touchMode == .stroke, let active = activeStrokeTouch, touches.contains(active), let e = engine {
            if !activeStrokeIsPencil && isPalmTouch(active) {
                cancelActiveStroke()
                return
            }
            let coalesced = event?.coalescedTouches(for: active) ?? [active]
            var samples: [es_raw_sample] = []
            samples.reserveCapacity(coalesced.count)
            for touch in coalesced {
                let s = makeSample(from: touch)
                if s.t_ms > lastSampleTimeMs {
                    lastSampleTimeMs = s.t_ms
                    samples.append(s)
                }
            }
            if !samples.isEmpty {
                let rc = samples.withUnsafeBufferPointer { buf in
                    es_stroke_add(e, buf.baseAddress, Int32(buf.count))
                }
                if rc != 0 {
                    cancelActiveStroke()
                    return
                }
            }
            updatePredictedSamples(for: active, event: event)
            needsFrontRender = true
            requestFrame()
            return
        }

        if touchMode == .multitouch && trackedFingerTouches.count == 2 && maxPointersInGesture == 2 {
            let p0 = touchPixelLocation(trackedFingerTouches[0])
            let p1 = touchPixelLocation(trackedFingerTouches[1])
            let midX = (p0.x + p1.x) * 0.5
            let midY = (p0.y + p1.y) * 0.5
            let span = max(1.0, hypot(p1.x - p0.x, p1.y - p0.y))
            let angle = atan2(p1.y - p0.y, p1.x - p0.x)

            totalPanDistPx += hypot(midX - prevMidX, midY - prevMidY)
            let scaleFactor = span / prevSpan
            var deltaAngle = angle - prevAngle
            if deltaAngle > .pi { deltaAngle -= 2.0 * .pi }
            if deltaAngle < -.pi { deltaAngle += 2.0 * .pi }

            pinchMaxScaleDelta = max(pinchMaxScaleDelta, abs(span / max(1.0, pinchStartSpan) - 1.0))

            viewTransform = viewTransform.applyingTwoFingerGesture(
                prevMidX: prevMidX,
                prevMidY: prevMidY,
                midX: midX,
                midY: midY,
                scaleFactor: scaleFactor,
                deltaAngleRad: deltaAngle
            )
            hasUserTransform = true
            syncMatrices()

            prevMidX = midX
            prevMidY = midY
            prevSpan = span
            prevAngle = angle

            needsFullRender = true
            requestFrame()
        }
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        if touchMode == .tool {
            if let current = toolTouch, touches.contains(current) {
                toolTouch = nil
                touchMode = .idle
                sendTool(.ended, current)
            }
            return
        }
        if touchMode == .stroke, let active = activeStrokeTouch, touches.contains(active) {
            if let e = engine {
                let coalesced = event?.coalescedTouches(for: active) ?? [active]
                var samples: [es_raw_sample] = []
                samples.reserveCapacity(coalesced.count)
                for touch in coalesced {
                    let s = makeSample(from: touch)
                    if s.t_ms > lastSampleTimeMs {
                        lastSampleTimeMs = s.t_ms
                        samples.append(s)
                    }
                }
                if !samples.isEmpty {
                    _ = samples.withUnsafeBufferPointer { buf in
                        es_stroke_add(e, buf.baseAddress, Int32(buf.count))
                    }
                }
                _ = es_stroke_end(e)
            }
            predictedSamples.removeAll(keepingCapacity: true)
            activeStrokeTouch = nil
            activeStrokeIsPencil = false
            touchMode = .idle
            needsFullRender = true
            requestFrame()
            notifyHistoryState()
            return
        }

        if touchMode == .multitouch {
            trackedFingerTouches.removeAll { touches.contains($0) }
            if trackedFingerTouches.isEmpty {
                let endMs = (touches.first?.timestamp ?? CACurrentMediaTime()) * 1000.0
                let durationMs = endMs - gestureDownMs
                let isTap = durationMs <= 350.0 && (maxPointersInGesture >= 3 || (totalPanDistPx < 40.0 && pinchMaxScaleDelta < 0.08))
                if isTap && maxPointersInGesture == 2 {
                    undo()
                } else if isTap && maxPointersInGesture >= 3 {
                    redo()
                }
                touchMode = .idle
                maxPointersInGesture = 0
            } else if trackedFingerTouches.count == 2 {
                updateTwoFingerBaseline()
            }
        }
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        if touchMode == .tool {
            if let current = toolTouch, touches.contains(current) {
                toolTouch = nil
                touchMode = .idle
                sendTool(.cancelled, current)
            }
            return
        }
        if touchMode == .stroke, let active = activeStrokeTouch, touches.contains(active) {
            cancelActiveStroke()
            return
        }
        if touchMode == .multitouch {
            trackedFingerTouches.removeAll { touches.contains($0) }
            if trackedFingerTouches.isEmpty {
                touchMode = .idle
                maxPointersInGesture = 0
            }
        }
    }

    private func retryPendingCancelIfNeeded() -> Bool {
        guard cancelPending else { return true }
        guard let e = engine, es_stroke_cancel(e) == 0 else { return false }
        cancelPending = false
        return true
    }

    private func beginStroke(with touch: UITouch, event: UIEvent?) {
        guard let e = engine, !backgrounded, retryPendingCancelIfNeeded() else { return }
        syncMatrices()

        let coalesced = event?.coalescedTouches(for: touch) ?? [touch]
        let rawSamples = coalesced.map { makeSample(from: $0) }
        guard var first = rawSamples.first else { return }

        strokeSeed &+= 1
        let tuning = brushTuning(brushId)
        let rc = viewScreenToCanvas.withUnsafeBufferPointer { mat in
            EngineTools.strokeBegin(
                e,
                brush: brushId,
                radius: baseRadius,
                argb: colorArgb,
                opacity: opacity,
                seed: strokeSeed,
                screenToCanvas: mat.baseAddress!,
                first: &first,
                tuning: tuning
            )
        }
        guard rc == 0 else { return }

        setHoverRing(nil)
        touchMode = .stroke
        activeStrokeTouch = touch
        activeStrokeIsPencil = (touch.type == .pencil)
        strokeStartMs = first.t_ms
        lastSampleTimeMs = first.t_ms

        var tail: [es_raw_sample] = []
        for sample in rawSamples.dropFirst() where sample.t_ms > lastSampleTimeMs {
            lastSampleTimeMs = sample.t_ms
            tail.append(sample)
        }
        if !tail.isEmpty {
            _ = tail.withUnsafeBufferPointer { buf in
                es_stroke_add(e, buf.baseAddress, Int32(buf.count))
            }
        }
        updatePredictedSamples(for: touch, event: event)
        needsFrontRender = true
        requestFrame()
    }

    private func endActiveStroke() {
        if let e = engine, activeStrokeTouch != nil {
            _ = es_stroke_end(e)
            notifyHistoryState()
        }
        predictedSamples.removeAll(keepingCapacity: true)
        activeStrokeTouch = nil
        activeStrokeIsPencil = false
        needsFullRender = true
        requestFrame()
    }

    private func cancelActiveStroke() {
        if let e = engine, activeStrokeTouch != nil {
            if es_stroke_cancel(e) != 0 {
                cancelPending = true
            }
        }
        predictedSamples.removeAll(keepingCapacity: true)
        activeStrokeTouch = nil
        activeStrokeIsPencil = false
        touchMode = .idle
        needsFullRender = true
        requestFrame()
    }

    private func enterMultitouchMode(timestampSec: Double) {
        touchMode = .multitouch
        maxPointersInGesture = trackedFingerTouches.count
        gestureDownMs = timestampSec * 1000.0
        totalPanDistPx = 0
        pinchMaxScaleDelta = 0
        if trackedFingerTouches.count >= 2 {
            updateTwoFingerBaseline()
            pinchStartSpan = prevSpan
        }
    }

    private func updateTwoFingerBaseline() {
        guard trackedFingerTouches.count >= 2 else { return }
        let p0 = touchPixelLocation(trackedFingerTouches[0])
        let p1 = touchPixelLocation(trackedFingerTouches[1])
        prevMidX = (p0.x + p1.x) * 0.5
        prevMidY = (p0.y + p1.y) * 0.5
        prevSpan = max(1.0, hypot(p1.x - p0.x, p1.y - p0.y))
        prevAngle = atan2(p1.y - p0.y, p1.x - p0.x)
    }

    private func updatePredictedSamples(for touch: UITouch, event: UIEvent?) {
        predictedSamples.removeAll(keepingCapacity: true)
        guard let predicted = event?.predictedTouches(for: touch) else { return }
        var lastT = lastSampleTimeMs
        for pt in predicted {
            let s = makeSample(from: pt)
            if s.t_ms > lastT {
                lastT = s.t_ms
                predictedSamples.append(s)
                if predictedSamples.count >= 16 { break }
            }
        }
    }

    private func touchPixelLocation(_ touch: UITouch) -> (x: Float, y: Float) {
        let loc = touch.preciseLocation(in: self)
        let scale = Float(contentScaleFactor)
        return (Float(loc.x) * scale, Float(loc.y) * scale)
    }

    private func makeSample(from touch: UITouch) -> es_raw_sample {
        let loc = touch.preciseLocation(in: self)
        let scale = Float(contentScaleFactor)
        let sx = Float(loc.x) * scale
        let sy = Float(loc.y) * scale
        let tMs = touch.timestamp * 1000.0

        let pressure: Float
        let tilt: Float
        let orientation: Float
        if touch.type == .pencil {
            let maxForce = touch.maximumPossibleForce
            pressure = maxForce > 0 ? pressureCurve(min(1.0, max(0.0, Float(touch.force / maxForce)))) : -1.0
            tilt = max(0.0, min(Float.pi * 0.5, Float(Double.pi * 0.5 - touch.altitudeAngle)))
            orientation = Float(touch.azimuthAngle(in: self))
        } else {
            pressure = -1.0
            tilt = 0.0
            orientation = 0.0
        }

        let major = touch.majorRadius > 0 ? Float(touch.majorRadius * 2.0) * scale : -1.0
        return es_raw_sample(
            sx: sx,
            sy: sy,
            t_ms: tMs,
            pressure: pressure,
            touch_major: major,
            tilt: tilt,
            orientation: orientation
        )
    }
}
