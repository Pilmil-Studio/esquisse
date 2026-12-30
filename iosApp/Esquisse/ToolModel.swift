import EsquisseEngine
import UIKit

enum CanvasTool: String, CaseIterable, Identifiable {
    case pipette, fill, selection, symmetry, brush, layers, text, vector, animation, variants, document
    var id: String { rawValue }
    var title: String { L("tool.\(rawValue)") }
}

enum SelectionShape: String, CaseIterable {
    case lasso, rectangle, wand
}

func L(_ key: String) -> String {
    NSLocalizedString(key, comment: "")
}

/// État des outils de l'écran de dessin. Tout se passe sur le thread principal, celui du moteur.
final class ToolModel: ObservableObject {
    /// `nil` : on dessine.
    @Published private(set) var tool: CanvasTool?
    @Published var canvasVisible = false
    @Published var fillOptions = FillOptions()
    @Published var selectionShape = SelectionShape.lasso
    @Published var selectionMode = SelectionMode.replace
    @Published private(set) var hasSelection = false
    /// Non nil : une transformation est en cours.
    @Published private(set) var transform: TransformState?
    @Published var symmetry = Symmetry() { didSet { applySymmetry() } }
    @Published private(set) var tunings: [Int32: BrushTuning] = [:]
    @Published private(set) var brushId: Int32 = 0
    @Published private(set) var paper = PaperSettings()
    @Published private(set) var nodes: [LayerNode] = []
    @Published var selectedNodes: Set<Int32> = []
    @Published private(set) var paintingMask = false
    @Published var text = TextEditing()
    @Published private(set) var historyCount = 0
    @Published private(set) var animation = AnimationSettings()
    @Published private(set) var frames: [LayerNode] = []
    @Published private(set) var currentFrame: Int32 = -1
    @Published var onionPrevious = true { didSet { syncAnimation() } }
    @Published var onionNext = true { didSet { syncAnimation() } }
    /// Faux : un geste trace ; vrai : il choisit et déplace un tracé.
    @Published var vectorMoving = false
    @Published var vectorWidth: Float = 8
    @Published var vectorClosed = false
    @Published var vectorFilled = false
    @Published private(set) var vectorLayer: Int32?
    @Published private(set) var selectedPath: Int32?

    /// Couleur prélevée : l'hôte la donne à la brosse.
    var onColorPicked: ((UInt32) -> Void)?
    var onBrushPicked: ((Int32) -> Void)?
    var onPaperChanged: ((PaperSettings) -> Void)?
    var onMessage: ((String) -> Void)?
    var onAnimationChanged: ((AnimationSettings) -> Void)?
    var onShare: ((URL) -> Void)?

    private weak var view: MetalCanvasView?
    private var path: [(canvas: CGPoint, view: CGPoint)] = []
    private var transformStart = CGSize.zero
    /// Vrai pendant qu'un outil modifie lui-même les calques : il ne réagit pas à ses propres notifications.
    private var muted = false
    private static let tuningKey = "brush.tunings"

    init() {
        if let data = UserDefaults.standard.data(forKey: Self.tuningKey),
           let stored = try? JSONDecoder().decode([Int32: BrushTuning].self, from: data) {
            tunings = stored
        }
    }

    // MARK: - Toile

    func attach(_ view: MetalCanvasView) {
        self.view = view
        view.brushTuning = { [weak self] brush in self?.tunings[brush] ?? BrushTuning() }
        view.onEngineReady = { [weak self] engine in self?.engineReady(engine) }
        view.onToolLayersChanged = { [weak self] in self?.layersChanged() }
        view.onHistoryJump = { [weak self] in self?.deselectPath() }
        view.onVisibilityChanged = { [weak self, weak view] visible in
            // Différé : la vue change de fenêtre pendant une mise à jour de l'interface.
            DispatchQueue.main.async {
                guard let self, let view, view === self.view else { return }
                self.canvasVisible = visible
                if !visible { self.select(nil) }
            }
        }
    }

    /// Réglages du feuillet ouvert, appliqués à la prochaine ouverture du moteur.
    func loadSheet(meta: [String: Any]) {
        paper = PaperSettings(meta: meta)
        animation = AnimationSettings(meta: meta)
    }

    private func engineReady(_ engine: OpaquePointer) {
        transform = nil
        hasSelection = false
        paintingMask = false
        selectedNodes = []
        frames = []
        currentFrame = -1
        vectorLayer = nil
        selectedPath = nil
        nodes = []
        historyCount = 0
        text.open(documentDir: view?.documentDir ?? "")
        _ = EngineTools.applyPaper(engine, paper)
        if let size = view?.documentSize {
            _ = EngineTools.setSymmetry(engine, symmetry, canvasWidth: size.width, canvasHeight: size.height)
        }
        // Un panneau resté ouvert montre le nouveau document.
        switch tool {
        case .layers: reloadNodes()
        case .text: reloadTexts()
        case .variants: reloadHistory()
        case .vector: reloadVector()
        case .animation: openAnimation()
        default: break
        }
    }

    private func layersChanged() {
        guard !muted else { return }
        switch tool {
        case .vector: _ = keepVectorLayer()
        case .animation: followActiveLayer()
        default: break
        }
    }

    private func muting(_ body: () -> Void) {
        let previous = muted
        muted = true
        body()
        muted = previous
    }

    // MARK: - Choix de l'outil

    func select(_ newTool: CanvasTool?) {
        if transform != nil { cancelTransform() }
        path = []
        view?.showToolPath([], closed: false)
        let next = newTool == tool ? nil : newTool
        if tool == .animation, next != .animation { closeAnimation() }
        selectedPath = nil
        if paintingMask, next != .layers { setPaintingMask(false) }
        // La sélection reste utile au panneau des calques (masque depuis la sélection).
        if hasSelection, next != .selection, next != .layers { clearSelection() }
        tool = next
        installHandler()
        switch tool {
        case .layers: reloadNodes()
        case .text: reloadTexts()
        case .variants: reloadHistory()
        case .brush: brushId = view?.currentBrush.id ?? 0
        case .vector: reloadVector()
        case .animation: openAnimation()
        default: break
        }
    }

    private func installHandler() {
        // Peindre un masque se fait à la brosse : le panneau des calques laisse dessiner.
        switch tool {
        case .pipette, .fill, .selection, .text, .vector:
            view?.toolHandler = { [weak self] touch in self?.handle(touch) }
        default:
            view?.toolHandler = nil
        }
    }

    func handle(_ touch: ToolTouch) {
        if transform != nil {
            dragTransform(touch)
            return
        }
        switch tool {
        case .pipette:
            if touch.phase == .ended { pick(at: touch.canvas) }
        case .fill:
            if touch.phase == .ended { fill(at: touch.canvas) }
        case .selection:
            trackSelection(touch)
        case .text:
            if touch.phase == .ended { text.draft.origin = touch.canvas }
        case .vector:
            trackVector(touch)
        default:
            break
        }
    }

    // MARK: - Pipette, remplissage

    private func pick(at point: CGPoint) {
        guard let argb = view?.query({ EngineTools.pickColor($0, at: point) }) ?? nil else { return }
        UISelectionFeedbackGenerator().selectionChanged()
        onColorPicked?(argb)
        select(nil)
    }

    private func fill(at point: CGPoint) {
        guard let view else { return }
        let argb = view.currentBrush.argb
        let options = fillOptions
        if view.perform({ EngineTools.fill($0, at: point, argb: argb, options: options) }) == true {
            UIImpactFeedbackGenerator(style: .light).impactOccurred()
        } else {
            onMessage?(L("error.fill"))
        }
    }

    // MARK: - Sélection

    private func trackSelection(_ touch: ToolTouch) {
        if selectionShape == .wand {
            guard touch.phase == .ended else { return }
            let options = fillOptions
            let mode = selectionMode
            view?.perform { _ = EngineTools.selectWand($0, at: touch.canvas, options: options, mode: mode) }
            refreshSelection()
            return
        }
        switch touch.phase {
        case .began:
            path = [(touch.canvas, touch.view)]
        case .moved:
            path.append((touch.canvas, touch.view))
        case .cancelled:
            path = []
        case .ended:
            path.append((touch.canvas, touch.view))
            let points = selectionShape == .rectangle
                ? EngineTools.rectangle(from: path[0].canvas, to: touch.canvas)
                : path.map(\.canvas)
            let mode = selectionMode
            view?.perform { _ = EngineTools.selectPolygon($0, points: points, mode: mode) }
            path = []
            refreshSelection()
        }
        let preview: [CGPoint]
        if selectionShape == .rectangle, let first = path.first, let last = path.last {
            preview = EngineTools.rectangle(from: first.view, to: last.view)
        } else {
            preview = path.map(\.view)
        }
        view?.showToolPath(preview, closed: selectionShape == .rectangle)
    }

    private func refreshSelection() {
        hasSelection = view?.query { EngineTools.selectionBounds($0) != nil } ?? false
    }

    private func selectionCommand(_ command: (OpaquePointer) -> Int32) {
        if view?.perform(command).map({ $0 >= 0 }) != true {
            onMessage?(L("error.selection"))
        }
        refreshSelection()
    }

    func selectAll() { selectionCommand { es_selection_all($0) } }
    func invertSelection() { selectionCommand { es_selection_invert($0) } }
    func clearSelection() { selectionCommand { es_selection_clear($0) } }
    func eraseSelection() { selectionCommand { es_selection_erase($0) } }
    func copySelection(cut: Bool) { selectionCommand { es_selection_to_new_layer($0, cut ? 1 : 0) } }

    // MARK: - Transformation

    func beginTransform() {
        guard let view, transform == nil else { return }
        let size = view.documentSize
        let box = view.query { EngineTools.selectionBounds($0) } ?? nil
        let pivot = box.map { CGPoint(x: $0.midX, y: $0.midY) }
            ?? CGPoint(x: size.width / 2, y: size.height / 2)
        guard view.perform({ es_transform_begin($0) }) == 0 else {
            onMessage?(L("error.transform"))
            return
        }
        transform = TransformState(pivot: pivot)
        view.toolHandler = { [weak self] touch in self?.handle(touch) }
    }

    func updateTransform(_ change: (inout TransformState) -> Void) {
        guard var next = transform else { return }
        change(&next)
        let matrix = next.matrix
        let rc = view?.perform { engine in
            matrix.withUnsafeBufferPointer { es_transform_update(engine, $0.baseAddress) }
        }
        if rc == 0 { transform = next }
    }

    private func dragTransform(_ touch: ToolTouch) {
        switch touch.phase {
        case .began:
            path = [(touch.canvas, touch.view)]
            transformStart = transform?.offset ?? .zero
        case .moved, .ended:
            guard let first = path.first?.canvas else { return }
            let start = transformStart
            updateTransform {
                $0.offset = CGSize(
                    width: start.width + touch.canvas.x - first.x,
                    height: start.height + touch.canvas.y - first.y
                )
            }
        case .cancelled:
            let start = transformStart
            updateTransform { $0.offset = start }
        }
    }

    func commitTransform() { endTransform { es_transform_commit($0) } }
    func cancelTransform() { endTransform { es_transform_cancel($0) } }

    private func endTransform(_ end: (OpaquePointer) -> Int32) {
        guard transform != nil else { return }
        if view?.perform(end) != 0 { onMessage?(L("error.transform")) }
        transform = nil
        refreshSelection()
        installHandler()
    }

    // MARK: - Symétrie, brosse, feuille

    private func applySymmetry() {
        guard let view else { return }
        let size = view.documentSize
        let symmetry = self.symmetry
        _ = view.query { EngineTools.setSymmetry($0, symmetry, canvasWidth: size.width, canvasHeight: size.height) }
    }

    func pickBrush(_ id: Int32) {
        brushId = id
        onBrushPicked?(id)
    }

    func setTuning(_ tuning: BrushTuning) {
        tunings[brushId] = tuning.isDefault ? nil : tuning
        if let data = try? JSONEncoder().encode(tunings) {
            UserDefaults.standard.set(data, forKey: Self.tuningKey)
        }
    }

    func setPaper(_ paper: PaperSettings) {
        self.paper = paper
        view?.perform { _ = EngineTools.applyPaper($0, paper) }
        onPaperChanged?(paper)
    }

    // MARK: - Calques, groupes, masques

    func reloadNodes() {
        nodes = view?.query { EngineTools.nodes($0) } ?? []
        selectedNodes.formIntersection(nodes.map(\.id))
        if selectedNodes.isEmpty, let active = view?.activeLayer { selectedNodes = [active] }
        refreshSelection()
    }

    var focusedNode: LayerNode? {
        selectedNodes.count == 1 ? nodes.first { selectedNodes.contains($0.id) } : nil
    }

    var activeLayerId: Int32 { view?.activeLayer ?? 0 }

    func focus(_ node: LayerNode) {
        if paintingMask { setPaintingMask(false) }
        selectedNodes = [node.id]
        if !node.isGroup { view?.adoptActiveLayer(node.id) }
    }

    func toggleSelected(_ node: LayerNode) {
        if paintingMask { setPaintingMask(false) }
        selectedNodes.formSymmetricDifference([node.id])
    }

    private func layerCommand(_ command: (OpaquePointer) -> Int32) {
        if view?.perform(command).map({ $0 >= 0 }) != true {
            onMessage?(L("error.layer"))
        }
        reloadNodes()
    }

    func updateNode(_ node: LayerNode) {
        layerCommand { EngineTools.setProps($0, node) ? 0 : -1 }
    }

    func moveFocused(by delta: Int) {
        guard let id = focusedNode?.id else { return }
        layerCommand { EngineTools.moveNode($0, id: id, by: delta) ? 0 : -1 }
    }

    func addGroup() { layerCommand { es_group_add($0, 0, -1) } }

    func groupSelected() {
        let ids = nodes.map(\.id).filter(selectedNodes.contains)
        guard !ids.isEmpty else { return }
        layerCommand { engine in ids.withUnsafeBufferPointer { es_group_wrap(engine, $0.baseAddress, Int32($0.count)) } }
    }

    func ungroupFocused() {
        guard let id = focusedNode?.id else { return }
        layerCommand { es_group_ungroup($0, id) }
    }

    func removeFocusedGroup() {
        guard let id = focusedNode?.id else { return }
        layerCommand { es_group_remove($0, id) }
    }

    /// `ES_MASK_*` : 0 tout révéler, 1 tout masquer, 2 depuis la sélection.
    func addMask(_ mode: Int32) {
        guard let id = focusedNode?.id else { return }
        layerCommand { es_layer_mask_add($0, id, mode) }
    }

    func invertMask() {
        guard let id = focusedNode?.id else { return }
        layerCommand { es_layer_mask_invert($0, id) }
    }

    func setMaskEnabled(_ enabled: Bool) {
        guard let id = focusedNode?.id else { return }
        layerCommand { es_layer_mask_set_enabled($0, id, enabled ? 1 : 0) }
    }

    func removeMask(apply: Bool) {
        guard let id = focusedNode?.id else { return }
        if paintingMask { setPaintingMask(false) }
        layerCommand { es_layer_mask_remove($0, id, apply ? 1 : 0) }
    }

    /// En cible Masque, la brosse peint le masque : noir cache, blanc révèle.
    func setPaintingMask(_ painting: Bool) {
        let node = focusedNode
        let rc = view?.query { engine -> Int32 in
            if painting, let node {
                let rc = es_edit_target_set_node(engine, node.id)
                if rc != 0 { return rc }
            }
            return es_edit_target_set(engine, painting ? 1 : 0)
        }
        paintingMask = painting && rc == 0
    }

    // MARK: - Texte

    func reloadTexts() {
        text.reload(view?.query { EngineTools.textLayers($0) } ?? [])
        if text.draft.origin == .zero, let size = view?.documentSize {
            text.draft.origin = CGPoint(x: size.width / 4, y: size.height / 3)
        }
    }

    func saveText() {
        guard let view, !text.draft.text.isEmpty else { return }
        var layer = text.draft
        layer.argb = view.currentBrush.argb
        guard let source = Bundle.main.url(forResource: layer.fontId, withExtension: nil, subdirectory: "fonts") else {
            onMessage?(L("error.text"))
            return
        }
        let dir = view.documentDir
        let id = view.perform { EngineTools.saveText($0, layer, documentDir: dir, fontSource: source) } ?? nil
        if let id {
            text.draft.id = id
        } else {
            onMessage?(L("error.text"))
        }
        reloadTexts()
    }

    func newText() {
        text.draft = TextLayer()
        reloadTexts()
    }

    // MARK: - Variantes

    func reloadHistory() {
        historyCount = Int(view?.query { es_history_count($0) } ?? 0)
    }

    /// Écrit dans `dir` le document tel qu'à l'étape `step`.
    func fork(step: Int, into dir: URL) -> Bool {
        view?.query { EngineTools.fork($0, step: step, into: dir) } ?? false
    }

    // MARK: - Animation

    private func openAnimation() {
        refreshFrames()
        guard !frames.isEmpty else { return }
        let active = view?.activeLayer ?? -1
        let all = view?.query { EngineTools.nodes($0) } ?? []
        currentFrame = frames.first { EngineTools.drawingLayer(all, frame: $0.id, active: active) == active }?.id
            ?? frames[0].id
        setAnimation { $0.active = true }
        syncAnimation()
    }

    private func closeAnimation() {
        let background = animation.backgroundId
        muting {
            view?.perform {
                _ = EngineTools.setAnimation(
                    $0, frame: -1, previous: -1, next: -1, background: background, enabled: false
                )
            }
        }
        setAnimation { $0.active = false }
    }

    private func refreshFrames() {
        let all = view?.query { EngineTools.nodes($0) } ?? []
        if animation.backgroundId >= 0, !all.contains(where: { $0.id == animation.backgroundId }) {
            animation.backgroundId = -1
        }
        frames = EngineTools.frames(all, background: animation.backgroundId)
        if !frames.contains(where: { $0.id == currentFrame }) {
            currentFrame = frames.first?.id ?? -1
        }
    }

    func setAnimation(_ change: (inout AnimationSettings) -> Void) {
        var next = animation
        change(&next)
        next.fps = min(AnimationSettings.fpsRange.upperBound, max(AnimationSettings.fpsRange.lowerBound, next.fps))
        guard next != animation else { return }
        animation = next
        onAnimationChanged?(next)
    }

    /// Le calque actif a changé hors de l'outil : l'image affichée devient celle qui le contient.
    private func followActiveLayer() {
        refreshFrames()
        let all = view?.query { EngineTools.nodes($0) } ?? []
        let root = EngineTools.rootNode(all, of: view?.activeLayer ?? -1)
        if let root, frames.contains(where: { $0.id == root }) { currentFrame = root }
        // Le fond partagé, visible sous toutes les images, reste dessinable.
        syncAnimation(adopting: root == nil || root != animation.backgroundId)
    }

    private func syncAnimation(adopting: Bool = true) {
        guard tool == .animation, let index = frames.firstIndex(where: { $0.id == currentFrame }) else { return }
        let frame = currentFrame
        let previous = onionPrevious && index > 0 ? frames[index - 1].id : -1
        let next = onionNext && index + 1 < frames.count ? frames[index + 1].id : -1
        let background = animation.backgroundId
        let all = view?.query { EngineTools.nodes($0) } ?? []
        muting {
            if adopting, let layer = EngineTools.drawingLayer(all, frame: frame, active: view?.activeLayer ?? -1) {
                view?.adoptActiveLayer(layer)
            }
            view?.perform {
                _ = EngineTools.setAnimation(
                    $0, frame: frame, previous: previous, next: next, background: background, enabled: true
                )
            }
        }
    }

    func selectFrame(_ id: Int32) {
        currentFrame = id
        syncAnimation()
    }

    /// La première image devient un fond vu sous toutes les autres.
    func setSharedBackground(_ shared: Bool) {
        refreshFrames()
        let first = frames.first?.id
        setAnimation { $0.backgroundId = shared && frames.count >= 2 ? first ?? -1 : -1 }
        refreshFrames()
        syncAnimation()
    }

    private func frameCommand(_ command: (OpaquePointer) -> Int32) {
        var id: Int32 = -1
        muting { id = view?.perform(command) ?? -1 }
        if id < 0 {
            onMessage?(L("error.layer"))
            return
        }
        refreshFrames()
        if frames.contains(where: { $0.id == id }) { currentFrame = id }
        syncAnimation()
    }

    func addFrame() { frameCommand { es_layer_add($0, es_layer_count($0)) } }

    func duplicateFrame() {
        let id = currentFrame
        frameCommand { es_layer_duplicate($0, id) }
    }

    func deleteFrame() {
        guard frames.count > 1, let node = frames.first(where: { $0.id == currentFrame }) else { return }
        frameCommand { node.isGroup ? es_group_remove($0, node.id) : es_layer_remove($0, node.id) }
    }

    func setHold(_ ticks: Int) {
        let id = currentFrame
        setAnimation { $0.holds[id] = ticks <= 1 ? nil : min(AnimationSettings.maxHold, ticks) }
    }

    func frameImages(maxSide: Int = 384) -> [(image: CGImage, hold: Int)] {
        let background = animation.backgroundId
        return frames.compactMap { frame in
            let image = view?.query {
                EngineTools.frameImage($0, frame: frame.id, background: background, maxSide: maxSide)
            } ?? nil
            return image.map { ($0, animation.hold(frame.id)) }
        }
    }

    func exportGif() {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("animation.gif")
        let ids = frames.map(\.id)
        let settings = animation
        if view?.query({ EngineTools.exportGif($0, to: url.path, frames: ids, settings: settings) }) == true {
            onShare?(url)
        } else {
            onMessage?(L("error.gif"))
        }
    }

    // MARK: - Vectoriel

    private func reloadVector() {
        let active = view?.activeLayer ?? -1
        let isVector = view?.query { EngineTools.isVectorLayer($0, id: active) } ?? false
        vectorLayer = isVector ? active : nil
        deselectPath()
    }

    private func deselectPath() {
        selectedPath = nil
        if tool == .vector { view?.showToolPath([], closed: false) }
    }

    /// Faux si le calque vectoriel montré n'est plus le calque actif : la sélection est alors abandonnée, et
    /// l'action demandée ne doit rien modifier.
    private func keepVectorLayer() -> Bool {
        guard let view else { return false }
        let active = view.activeLayer
        let isVector = view.query { EngineTools.isVectorLayer($0, id: active) } ?? false
        if vectorLayer == (isVector ? active : nil) { return true }
        reloadVector()
        return false
    }

    func addVectorLayer() {
        let id = view?.perform { es_vector_layer_add($0, 0, -1) } ?? -1
        guard id > 0 else {
            onMessage?(L("error.layer"))
            return
        }
        view?.adoptActiveLayer(id)
        reloadVector()
    }

    private func trackVector(_ touch: ToolTouch) {
        guard let view else { return }
        _ = keepVectorLayer()
        guard let layer = vectorLayer else {
            if touch.phase == .ended { onMessage?(L("vector.needLayer")) }
            return
        }
        switch touch.phase {
        case .began:
            path = [(touch.canvas, touch.view)]
            if vectorMoving {
                let hit = view.query {
                    es_vector_path_hit($0, layer, Float(touch.canvas.x), Float(touch.canvas.y), 24)
                } ?? -1
                selectedPath = hit >= 0 ? hit : nil
                showSelectedPath()
            }
        case .moved:
            path.append((touch.canvas, touch.view))
            if !vectorMoving { view.showToolPath(path.map(\.view), closed: false) }
        case .cancelled:
            path = []
            view.showToolPath([], closed: false)
        case .ended:
            path.append((touch.canvas, touch.view))
            if vectorMoving {
                moveSelectedPath(from: path[0].canvas, to: touch.canvas)
            } else {
                addPath(layer: layer, points: path.map(\.canvas))
                view.showToolPath([], closed: false)
            }
            path = []
        }
    }

    private func addPath(layer: Int32, points: [CGPoint]) {
        guard let argb = view?.currentBrush.argb else { return }
        let vector = VectorPath(
            strokeArgb: argb,
            fillArgb: vectorFilled ? argb : 0,
            width: vectorWidth,
            closed: vectorClosed || vectorFilled,
            nodes: EngineTools.simplify(points, tolerance: 2)
        )
        guard vector.nodes.count >= 2 else { return }
        if view?.perform({ EngineTools.addPath($0, layer: layer, vector) }) != true {
            onMessage?(L("error.layer"))
        }
    }

    private func showSelectedPath() {
        guard let view, let layer = vectorLayer, let index = selectedPath,
              let vector = view.query({ EngineTools.path($0, layer: layer, index: index) }) ?? nil else {
            view?.showToolPath([], closed: false)
            return
        }
        view.showToolPath(vector.nodes.map { view.viewPoint($0) }, closed: vector.closed)
    }

    private func moveSelectedPath(from start: CGPoint, to end: CGPoint) {
        guard keepVectorLayer(), let layer = vectorLayer, let index = selectedPath, start != end else { return }
        view?.perform {
            _ = es_vector_path_translate($0, layer, index, Float(end.x - start.x), Float(end.y - start.y))
        }
        showSelectedPath()
    }

    /// Applique la couleur de la brosse et l'épaisseur au tracé choisi.
    func restyleSelectedPath() {
        guard let view, keepVectorLayer(), let layer = vectorLayer, let index = selectedPath else { return }
        let argb = view.currentBrush.argb
        let width = vectorWidth
        if view.perform({ EngineTools.restylePath($0, layer: layer, index: index, argb: argb, width: width) }) != true {
            onMessage?(L("error.layer"))
        }
        showSelectedPath()
    }

    func removeSelectedPath() {
        guard keepVectorLayer(), let layer = vectorLayer, let index = selectedPath else { return }
        view?.perform { _ = es_vector_path_remove($0, layer, index) }
        selectedPath = nil
        showSelectedPath()
    }

    func rasterizeVectorLayer() {
        guard keepVectorLayer(), let layer = vectorLayer else { return }
        view?.perform { _ = es_vector_layer_rasterize($0, layer) }
        reloadVector()
    }

    func exportSvg() {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("esquisse.svg")
        if view?.query({ EngineTools.exportSvg($0, to: url.path) }) == true {
            onShare?(url)
        } else {
            onMessage?(L("error.svg"))
        }
    }

    func importSvg(_ url: URL) {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        let id = view?.perform { engine in url.path.withCString { es_import_svg_layer(engine, $0) } } ?? -1
        if id > 0 {
            view?.adoptActiveLayer(id)
        } else {
            onMessage?(L("error.svg"))
        }
        reloadVector()
    }
}
