import UIKit
import Metal
import QuartzCore
import EsquisseEngine

/// Vue de toile Metal haute fréquence (jusqu'à 120 Hz ProMotion) avec prise en charge complète
/// de l'Apple Pencil (échantillons coalescés, prédits, pression, inclinaison, azimut, rejet de paume).
final class MetalCanvasView: UIView {
    override class var layerClass: AnyClass { CAMetalLayer.self }

    var metalLayer: CAMetalLayer {
        guard let ml = layer as? CAMetalLayer else {
            fatalError("CAMetalLayer attendu pour MetalCanvasView")
        }
        return ml
    }

    private var engine: OpaquePointer?
    private var backend: UnsafeMutableRawPointer?
    private var displayLink: CADisplayLink?

    private var activeStrokeTouch: UITouch?
    private var activeStrokeIsPencil = false
    private var needsFrontRender = false
    private var needsFullRender = true
    private var predictedSamples: [es_raw_sample] = []

    /// Matrice identité 3×3 par défaut (écran <-> toile) en attendant la caméra complète.
    private var viewCanvasToScreen: [Float] = [
        1, 0, 0,
        0, 1, 0,
        0, 0, 1,
    ]
    private var viewScreenToCanvas: [Float] = [
        1, 0, 0,
        0, 1, 0,
        0, 0, 1,
    ]

    private var brushId: Int32 = 0 // ES_BRUSH_PENCIL
    private var baseRadius: Float = 8.0
    private var colorArgb: UInt32 = 0xFF1A1A1A
    private var opacity: Float = 1.0
    private var strokeSeed: UInt64 = 1

    private var observers: [NSObjectProtocol] = []

    override init(frame: CGRect) {
        super.init(frame: frame)
        commonInit()
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        commonInit()
    }

    deinit {
        stopDisplayLink()
        observers.forEach { NotificationCenter.default.removeObserver($0) }
        observers.removeAll()
        if let e = engine {
            es_doc_close(e)
            es_engine_destroy(e)
            engine = nil
        }
        if let b = backend {
            es_metal_backend_destroy(b)
            backend = nil
        }
    }

    private func commonInit() {
        isMultipleTouchEnabled = true
        contentScaleFactor = UIScreen.main.scale

        metalLayer.pixelFormat = .bgra8Unorm
        metalLayer.framebufferOnly = false
        metalLayer.contentsScale = contentScaleFactor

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
                self?.checkpointDocument()
            }
        )
        observers.append(
            nc.addObserver(
                forName: UIApplication.didEnterBackgroundNotification,
                object: nil,
                queue: .main
            ) { [weak self] _ in
                self?.checkpointDocument()
            }
        )
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        let scale = window?.screen.scale ?? UIScreen.main.scale
        contentScaleFactor = scale
        metalLayer.contentsScale = scale
        let drawableW = max(1, Int(bounds.width * scale))
        let drawableH = max(1, Int(bounds.height * scale))
        metalLayer.drawableSize = CGSize(width: drawableW, height: drawableH)

        if engine == nil, bounds.width > 0, bounds.height > 0 {
            initializeEngine(width: drawableW, height: drawableH, dpPerPx: Float(1.0 / scale))
        }
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window != nil {
            startDisplayLink()
        } else {
            stopDisplayLink()
        }
    }

    private func initializeEngine(width: Int, height: Int, dpPerPx: Float) {
        let layerPtr = Unmanaged.passUnretained(metalLayer).toOpaque()
        guard let b = es_metal_backend_create(layerPtr) else { return }
        backend = b

        var cfg = es_config(
            budget_bytes: 256 * 1024 * 1024,
            canvas_w: UInt32(width),
            canvas_h: UInt32(height),
            dp_per_px: dpPerPx
        )
        guard let e = es_engine_create(&cfg, b) else {
            es_metal_backend_destroy(b)
            backend = nil
            return
        }
        engine = e

        let docDir = PlatformIos.defaultDocumentDirectory()
        docDir.withCString { cStr in
            _ = es_doc_open(e, cStr)
        }
        needsFullRender = true
    }

    private func startDisplayLink() {
        guard displayLink == nil else { return }
        let link = CADisplayLink(target: self, selector: #selector(onDisplayLink(_:)))
        link.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: 120, preferred: 120)
        link.add(to: .main, forMode: .common)
        displayLink = link
    }

    private func stopDisplayLink() {
        displayLink?.invalidate()
        displayLink = nil
    }

    @objc private func onDisplayLink(_ link: CADisplayLink) {
        guard let e = engine else { return }
        if needsFullRender {
            needsFullRender = false
            needsFrontRender = false
            viewCanvasToScreen.withUnsafeBufferPointer { mat in
                es_render_full(e, mat.baseAddress)
            }
        } else if needsFrontRender {
            needsFrontRender = false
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
    }

    func handleMemoryWarning() {
        guard let e = engine else { return }
        es_trim(e, 2) // ES_TRIM_RUNNING_CRITICAL
        if let b = backend {
            es_metal_backend_release_memory(b)
        }
    }

    func checkpointDocument() {
        guard let e = engine else { return }
        _ = es_doc_checkpoint(e)
    }

    // MARK: - Apple Pencil & Touch Input

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        // Rejet de paume : si un stylet est déjà actif, ignorer les contacts directs.
        if activeStrokeTouch != nil {
            if !activeStrokeIsPencil, let pencil = touches.first(where: { $0.type == .pencil }) {
                cancelActiveStroke()
                beginStroke(with: pencil, event: event)
            }
            return
        }

        let chosen = touches.first(where: { $0.type == .pencil }) ?? touches.first
        guard let touch = chosen else { return }
        beginStroke(with: touch, event: event)
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let active = activeStrokeTouch, touches.contains(active), let e = engine else { return }
        let coalesced = event?.coalescedTouches(for: active) ?? [active]
        var samples = coalesced.map { makeSample(from: $0) }
        if !samples.isEmpty {
            samples.withUnsafeBufferPointer { buf in
                _ = es_stroke_add(e, buf.baseAddress, Int32(buf.count))
            }
        }
        let predicted = event?.predictedTouches(for: active) ?? []
        predictedSamples = predicted.map { makeSample(from: $0) }
        needsFrontRender = true
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let active = activeStrokeTouch, touches.contains(active) else { return }
        if let e = engine {
            let coalesced = event?.coalescedTouches(for: active) ?? [active]
            let samples = coalesced.map { makeSample(from: $0) }
            if !samples.isEmpty {
                samples.withUnsafeBufferPointer { buf in
                    _ = es_stroke_add(e, buf.baseAddress, Int32(buf.count))
                }
            }
            _ = es_stroke_end(e)
        }
        predictedSamples.removeAll(keepingCapacity: true)
        activeStrokeTouch = nil
        activeStrokeIsPencil = false
        needsFullRender = true
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let active = activeStrokeTouch, touches.contains(active) else { return }
        cancelActiveStroke()
    }

    private func beginStroke(with touch: UITouch, event: UIEvent?) {
        guard let e = engine else { return }
        activeStrokeTouch = touch
        activeStrokeIsPencil = (touch.type == .pencil)
        strokeSeed &+= 1

        let coalesced = event?.coalescedTouches(for: touch) ?? [touch]
        let allSamples = coalesced.map { makeSample(from: $0) }
        guard var first = allSamples.first else { return }

        let rc = viewScreenToCanvas.withUnsafeBufferPointer { mat in
            es_stroke_begin(
                e,
                brushId,
                baseRadius,
                colorArgb,
                opacity,
                strokeSeed,
                mat.baseAddress,
                &first
            )
        }
        if rc == 0, allSamples.count > 1 {
            Array(allSamples.dropFirst()).withUnsafeBufferPointer { buf in
                _ = es_stroke_add(e, buf.baseAddress, Int32(buf.count))
            }
        }
        let predicted = event?.predictedTouches(for: touch) ?? []
        predictedSamples = predicted.map { makeSample(from: $0) }
        needsFrontRender = true
    }

    private func cancelActiveStroke() {
        if let e = engine {
            _ = es_stroke_cancel(e)
        }
        predictedSamples.removeAll(keepingCapacity: true)
        activeStrokeTouch = nil
        activeStrokeIsPencil = false
        needsFullRender = true
    }

    private func makeSample(from touch: UITouch) -> es_raw_sample {
        let loc = touch.location(in: self)
        let scale = Float(contentScaleFactor)
        let sx = Float(loc.x) * scale
        let sy = Float(loc.y) * scale
        let tMs = touch.timestamp * 1000.0

        let pressure: Float
        let tilt: Float
        let orientation: Float
        if touch.type == .pencil {
            let maxForce = touch.maximumPossibleForce
            pressure = maxForce > 0 ? min(1.0, max(0.0, Float(touch.force / maxForce))) : -1.0
            // UIKit altitudeAngle : pi/2 = vertical, 0 = plat. Le moteur attend 0 = vertical, pi/2 = plat.
            tilt = max(0.0, min(Float.pi / 2.0, Float(Double.pi / 2.0 - touch.altitudeAngle)))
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
