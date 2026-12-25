import SwiftUI
import EsquisseShared

/// Point d'entrée unique de l'application iOS / iPadOS (SwiftUI + Compose Multiplatform + Metal).
@main
struct EsquisseApp: App {
    @StateObject private var coordinator = EsquisseIosCoordinator()

    var body: some Scene {
        WindowGroup {
            ComposeRootView(coordinator: coordinator)
                .ignoresSafeArea()
        }
    }
}

private struct ComposeRootView: UIViewControllerRepresentable {
    let coordinator: EsquisseIosCoordinator

    func makeUIViewController(context: Context) -> UIViewController {
        MainViewControllerKt.MainViewController(actions: coordinator, state: coordinator.state)
    }

    func updateUIViewController(_ uiViewController: UIViewController, context: Context) {}
}

/// Fait le lien entre l'interface Compose Multiplatform (`IosCanvasActions`), le stockage local
/// (`PlatformIos.sharedNotebook`) et la vue de toile Metal (`MetalCanvasView`).
final class EsquisseIosCoordinator: ObservableObject, IosCanvasActions {
    let state = IosUiState()
    private weak var canvasView: MetalCanvasView?
    private let repo = PlatformIos.sharedNotebook

    init() {
        refreshFeuillets()
        if let first = state.feuillets.first {
            state.activeFeuillet = first
        }
    }

    private func refreshFeuillets() {
        state.feuillets = repo.listFeuillets().map { meta in
            IosFeuilletItem(
                id: meta.id,
                carnetId: meta.carnetId,
                title: meta.title,
                widthPx: Int32(meta.widthPx),
                heightPx: Int32(meta.heightPx),
                updatedAtMs: meta.updatedAtMs,
                dirPath: meta.dirURL.path
            )
        }
    }

    func createCanvasView() -> UIView {
        let active = state.activeFeuillet
        let dir = active?.dirPath ?? PlatformIos.defaultDocumentDirectory()
        let w = Int(active?.widthPx ?? 2048)
        let h = Int(active?.heightPx ?? 2048)
        let view = MetalCanvasView(frame: .zero, documentDir: dir, canvasWidth: w, canvasHeight: h)
        view.setBrush(
            id: state.activeBrushId,
            radiusPx: state.brushRadiusPx,
            opacity: state.brushOpacity,
            colorArgb: state.brushColorArgb
        )
        view.onHistoryChanged = { [weak self] canUndo, canRedo in
            self?.state.canUndo = canUndo
            self?.state.canRedo = canRedo
        }
        view.onLayersChanged = { [weak self] layers, activeId in
            guard let self else { return }
            self.state.activeLayerId = activeId
            self.state.layers = layers.map { layer in
                IosLayerItem(
                    id: layer.id,
                    name: layer.name,
                    opacity: layer.opacity,
                    visible: layer.visible,
                    active: layer.id == activeId
                )
            }
        }
        view.onBrushChanged = { [weak self] newBrushId in
            self?.state.activeBrushId = newBrushId
        }
        view.onDocumentReady = { [weak self, weak view] dir, widthPx, heightPx in
            guard let self, let view, view === self.canvasView else { return }
            self.handleDocumentReady(dir: dir, widthPx: widthPx, heightPx: heightPx)
        }
        self.canvasView = view
        return view
    }

    func listFeuillets() -> [IosFeuilletItem] {
        refreshFeuillets()
        return state.feuillets
    }

    func createFeuillet(title: String, widthPx: Int32, heightPx: Int32) -> IosFeuilletItem? {
        guard let created = repo.createFeuillet(
            title: title,
            widthPx: Int(widthPx),
            heightPx: Int(heightPx)
        ) else {
            return nil
        }
        refreshFeuillets()
        return state.feuillets.first { $0.id == created.id }
    }

    func openFeuillet(feuilletId: String) {
        guard let meta = repo.findFeuillet(id: feuilletId) else { return }
        if state.activeFeuillet == nil {
            // Depuis la galerie, l'interface crée une nouvelle toile : l'ancienne, peut-être encore en vie, est fermée.
            canvasView?.retire()
            canvasView = nil
        }
        let item = IosFeuilletItem(
            id: meta.id,
            carnetId: meta.carnetId,
            title: meta.title,
            widthPx: Int32(meta.widthPx),
            heightPx: Int32(meta.heightPx),
            updatedAtMs: meta.updatedAtMs,
            dirPath: meta.dirURL.path
        )
        state.activeFeuillet = item
        canvasView?.openDocument(dir: meta.dirURL.path, widthPx: meta.widthPx, heightPx: meta.heightPx)
    }

    func renameFeuillet(feuilletId: String, newTitle: String) {
        _ = repo.renameFeuillet(id: feuilletId, newTitle: newTitle)
        refreshFeuillets()
    }

    func deleteFeuillet(feuilletId: String) {
        if state.activeFeuillet?.id == feuilletId {
            state.activeFeuillet = nil
        }
        pendingImports.removeAll { $0.feuilletId == feuilletId }
        _ = repo.deleteFeuillet(id: feuilletId)
        refreshFeuillets()
    }

    func setBrush(brushId: Int32, radiusPx: Float, opacity: Float, colorArgb: Int32) {
        canvasView?.setBrush(id: brushId, radiusPx: radiusPx, opacity: opacity, colorArgb: colorArgb)
    }

    func undo_() {
        canvasView?.undo()
    }

    func redo_() {
        canvasView?.redo()
    }

    func resetView() {
        canvasView?.resetView()
    }

    func addLayer() {
        canvasView?.addLayer()
    }

    func removeLayer(layerId: Int32) {
        canvasView?.removeLayer(id: layerId)
    }

    func setActiveLayer(layerId: Int32) {
        canvasView?.setActiveLayer(id: layerId)
    }

    func setLayerVisible(layerId: Int32, visible: Bool) {
        canvasView?.setLayerVisible(id: layerId, visible: visible)
    }

    func setLayerOpacity(layerId: Int32, opacity: Float) {
        canvasView?.setLayerOpacity(id: layerId, opacity: opacity)
    }

    func checkpoint() {
        canvasView?.checkpointDocument()
        if let active = state.activeFeuillet {
            repo.touchFeuillet(id: active.id)
        }
    }

    func exportCurrent(format: String) {
        guard let view = canvasView else { return }
        let baseName = (state.activeFeuillet?.title ?? "esquisse")
            .replacingOccurrences(of: "/", with: "-")
            .replacingOccurrences(of: " ", with: "_")

        switch format {
        case "png":
            let url = PlatformIos.temporaryExportURL(fileName: "\(baseName).png")
            if view.exportPng(to: url.path, withPaper: true) {
                PlatformIos.presentShareSheet(url: url)
            }
        case "jpg":
            let url = PlatformIos.temporaryExportURL(fileName: "\(baseName).jpg")
            if view.exportJpg(to: url.path, quality: 92) {
                PlatformIos.presentShareSheet(url: url)
            }
        case "ora":
            let url = PlatformIos.temporaryExportURL(fileName: "\(baseName).ora")
            if view.exportOra(to: url.path) {
                PlatformIos.presentShareSheet(url: url)
            }
        case "psd":
            let url = PlatformIos.temporaryExportURL(fileName: "\(baseName).psd")
            if view.exportPsd(to: url.path) {
                PlatformIos.presentShareSheet(url: url)
            }
        case "pdf":
            let url = PlatformIos.temporaryExportURL(fileName: "\(baseName).pdf")
            if let page = view.renderThumbnailRgba(maxSide: 2048),
               PlatformIos.exportRgbaPagesToPdf(outputURL: url, pages: [page]) {
                PlatformIos.presentShareSheet(url: url)
            }
        case "mp4":
            exportTimelapse(from: view, baseName: baseName)
        default:
            break
        }
    }

    /// Encode au fil de l'eau : une seule image en mémoire, produite sur le thread du moteur (principal) à la demande
    /// de l'encodeur, qui tourne sur sa propre file.
    private func exportTimelapse(from view: MetalCanvasView, baseName: String) {
        guard let source = TimelapseFrameSource(view: view, maxSide: 1080, strokesPerFrame: 2) else { return }
        let outURL = PlatformIos.temporaryExportURL(fileName: "\(baseName)-timelapse.mp4")
        PlatformIos.exportTimelapseMp4(
            outputURL: outURL,
            width: source.width,
            height: source.height,
            fps: 24,
            nextRgbaFrame: { source.next() },
            completion: { ok in
                source.close()
                if ok && !source.failed {
                    PlatformIos.presentShareSheet(url: outURL)
                } else {
                    try? FileManager.default.removeItem(at: outURL)
                }
            }
        )
    }

    // MARK: - Importation

    private struct PendingImport {
        let feuilletId: String
        let width: Int
        let height: Int
        let rgba: [UInt8]
    }

    /// Images choisies avant que la toile de leur feuillet ne soit prête (import depuis la galerie, démarrage).
    private var pendingImports: [PendingImport] = []

    private func importIntoActiveFeuillet(title: String, image: (width: Int, height: Int, rgba: [UInt8])) {
        let targetId: String
        if let active = state.activeFeuillet {
            targetId = active.id
        } else {
            guard let created = repo.createFeuillet(title: title, widthPx: image.width, heightPx: image.height) else {
                state.statusMessage = "Import impossible."
                return
            }
            targetId = created.id
        }
        pendingImports.append(
            PendingImport(feuilletId: targetId, width: image.width, height: image.height, rgba: image.rgba)
        )
        if state.activeFeuillet == nil {
            refreshFeuillets()
            openFeuillet(feuilletId: targetId)
        }
        runPendingImports()
    }

    private func runPendingImports() {
        guard let active = state.activeFeuillet, let view = canvasView,
              view.isDocumentReady, view.documentDir == active.dirPath else { return }
        let ready = pendingImports.filter { $0.feuilletId == active.id }
        pendingImports.removeAll { $0.feuilletId == active.id }
        for item in ready where !view.importImageRgba(item.rgba, width: item.width, height: item.height) {
            state.statusMessage = "Import impossible."
        }
    }

    private func handleDocumentReady(dir: String, widthPx: Int, heightPx: Int) {
        guard let active = state.activeFeuillet, active.dirPath == dir else { return }
        // La taille d'un fichier ORA ou PSD n'est connue qu'une fois le document ouvert.
        if repo.updateFeuilletSize(id: active.id, widthPx: widthPx, heightPx: heightPx) {
            refreshFeuillets()
            state.activeFeuillet = state.feuillets.first { $0.id == active.id } ?? active
        }
        runPendingImports()
    }

    func presentImportPicker() {
        PlatformIos.presentImportPicker(from: nil) { [weak self] url in
            guard let self, let url else { return }
            let ext = url.pathExtension.lowercased()
            if ext == "ora" || ext == "psd" {
                let title = url.deletingPathExtension().lastPathComponent
                guard let created = self.repo.createFeuillet(title: title, widthPx: 2048, heightPx: 2048) else {
                    return
                }
                let rc = IosEngineFiles.shared.importDocument(
                    srcPath: url.path,
                    destDir: created.dirURL.path,
                    canvasMaxSide: 4096
                )
                if rc == 0 {
                    self.refreshFeuillets()
                    self.openFeuillet(feuilletId: created.id)
                } else {
                    _ = self.repo.deleteFeuillet(id: created.id)
                    self.state.statusMessage = "Import impossible (\(ext.uppercased()))."
                }
            } else if ext == "pdf" {
                if let page = PlatformIos.renderPdfFirstPageRgba(url: url, maxSide: 2048) {
                    self.importIntoActiveFeuillet(title: url.deletingPathExtension().lastPathComponent, image: page)
                }
            } else if ext == "png" || ext == "jpg" || ext == "jpeg" {
                if let decoded = PlatformIos.decodeImageRgba(at: url, maxSide: 4096) {
                    self.importIntoActiveFeuillet(title: url.deletingPathExtension().lastPathComponent, image: decoded)
                }
            } else {
                self.state.statusMessage = "Format importé : \(url.lastPathComponent)"
            }
        }
    }
}

/// Images d'un timelapse demandées une à une par l'encodeur. Le tampon est réutilisé d'une image à l'autre.
private final class TimelapseFrameSource {
    let width: Int
    let height: Int
    private(set) var failed = false

    private weak var view: MetalCanvasView?
    private let session: Int
    private var buffer: [UInt8]
    private var firstPending = true

    /// Thread principal. Produit la première image, qui fixe la taille de la vidéo.
    init?(view: MetalCanvasView, maxSide: Int, strokesPerFrame: Int) {
        guard let session = view.openTimelapse(maxSide: maxSide, strokesPerFrame: strokesPerFrame) else { return nil }
        var first = [UInt8](repeating: 0, count: maxSide * maxSide * 4)
        guard case let .frame(width, height) = view.nextTimelapseFrame(session: session, into: &first) else {
            view.closeTimelapse(session: session)
            return nil
        }
        self.view = view
        self.session = session
        self.width = width
        self.height = height
        self.buffer = first
    }

    /// Appelé depuis la file de l'encodeur ; `nil` à la fin du timelapse ou si le document a été fermé entre-temps.
    func next() -> [UInt8]? {
        if firstPending {
            firstPending = false
            return buffer
        }
        return DispatchQueue.main.sync { () -> [UInt8]? in
            guard let view else {
                failed = true
                return nil
            }
            switch view.nextTimelapseFrame(session: session, into: &buffer) {
            case let .frame(width, height) where width == self.width && height == self.height:
                return buffer
            case .end:
                return nil
            default:
                failed = true
                return nil
            }
        }
    }

    /// Thread principal.
    func close() {
        view?.closeTimelapse(session: session)
    }
}
