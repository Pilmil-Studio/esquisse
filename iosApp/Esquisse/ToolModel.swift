import EsquisseEngine
import UIKit

enum CanvasTool: String, CaseIterable, Identifiable {
    case pipette, fill, selection, symmetry, brush, layers, text, variants, document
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
    @Published var textDraft = TextLayer()
    @Published private(set) var textLayers: [TextLayer] = []
    @Published private(set) var historyCount = 0

    /// Couleur prélevée : l'hôte la donne à la brosse.
    var onColorPicked: ((UInt32) -> Void)?
    var onBrushPicked: ((Int32) -> Void)?
    var onPaperChanged: ((PaperSettings) -> Void)?
    var onMessage: ((String) -> Void)?

    private weak var view: MetalCanvasView?
    private var path: [(canvas: CGPoint, view: CGPoint)] = []
    private var transformStart = CGSize.zero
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
        view.onVisibilityChanged = { [weak self, weak view] visible in
            // Différé : la vue change de fenêtre pendant une mise à jour de l'interface.
            DispatchQueue.main.async {
                guard let self, let view, view === self.view else { return }
                self.canvasVisible = visible
                if !visible { self.select(nil) }
            }
        }
    }

    /// Réglages de la feuille ouverte, appliqués à la prochaine ouverture du moteur.
    func loadPaper(_ paper: PaperSettings) {
        self.paper = paper
    }

    private func engineReady(_ engine: OpaquePointer) {
        transform = nil
        hasSelection = false
        paintingMask = false
        selectedNodes = []
        _ = EngineTools.applyPaper(engine, paper)
        if let size = view?.documentSize {
            _ = EngineTools.setSymmetry(engine, symmetry, canvasWidth: size.width, canvasHeight: size.height)
        }
    }

    // MARK: - Choix de l'outil

    func select(_ newTool: CanvasTool?) {
        if transform != nil { cancelTransform() }
        path = []
        view?.showToolPath([], closed: false)
        let next = newTool == tool ? nil : newTool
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
        default: break
        }
    }

    private func installHandler() {
        // Peindre un masque se fait à la brosse : le panneau des calques laisse dessiner.
        switch tool {
        case .pipette, .fill, .selection, .text:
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
            if touch.phase == .ended { textDraft.origin = touch.canvas }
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
        textLayers = view?.query { EngineTools.textLayers($0) } ?? []
        if textDraft.id != 0, !textLayers.contains(where: { $0.id == textDraft.id }) { textDraft.id = 0 }
        if textDraft.origin == .zero, let size = view?.documentSize {
            textDraft.origin = CGPoint(x: size.width / 4, y: size.height / 3)
        }
    }

    func saveText() {
        guard let view, !textDraft.text.isEmpty else { return }
        var layer = textDraft
        layer.argb = view.currentBrush.argb
        guard let source = Bundle.main.url(forResource: layer.fontId, withExtension: nil, subdirectory: "fonts") else {
            onMessage?(L("error.text"))
            return
        }
        let dir = view.documentDir
        let id = view.perform { EngineTools.saveText($0, layer, documentDir: dir, fontSource: source) } ?? nil
        if let id {
            textDraft.id = id
        } else {
            onMessage?(L("error.text"))
        }
        reloadTexts()
    }

    func newText() {
        textDraft = TextLayer()
        reloadTexts()
    }

    // MARK: - Variantes

    func reloadHistory() {
        historyCount = Int(view?.query { es_history_count($0) } ?? 0)
    }

    /// Écrit dans `dir` le document tel qu'à l'étape `step`.
    func fork(step: Int, into dir: URL) -> Bool {
        view?.query { engine -> Bool in
            _ = es_doc_checkpoint(engine)
            return dir.path.withCString { es_history_fork(engine, Int32(step), $0) } >= 0
        } ?? false
    }
}
