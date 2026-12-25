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
        _ = repo.deleteFeuillet(id: feuilletId)
        refreshFeuillets()
    }

    func setBrush(brushId: Int32, radiusPx: Float, opacity: Float, colorArgb: Int32) {
        canvasView?.setBrush(id: brushId, radiusPx: radiusPx, opacity: opacity, colorArgb: colorArgb)
    }

    func undo() {
        canvasView?.undo()
    }

    func redo() {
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

    private func exportTimelapse(from view: MetalCanvasView, baseName: String) {
        let maxSide = 1080
        guard view.openTimelapse(maxSide: maxSide, strokesPerFrame: 2) else { return }
        var buffer = [UInt8](repeating: 0, count: maxSide * maxSide * 4)
        var frames: [(width: Int, height: Int, rgba: [UInt8])] = []
        while true {
            let next = view.nextTimelapseFrame(into: &buffer)
            if !next.hasFrame { break }
            let byteCount = next.width * next.height * 4
            frames.append((next.width, next.height, Array(buffer.prefix(byteCount))))
        }
        view.closeTimelapse()

        guard let first = frames.first else { return }
        let outURL = PlatformIos.temporaryExportURL(fileName: "\(baseName)-timelapse.mp4")
        var idx = 0
        PlatformIos.exportTimelapseMp4(
            outputURL: outURL,
            width: first.width,
            height: first.height,
            fps: 24,
            nextRgbaFrame: {
                guard idx < frames.count else { return nil }
                let data = frames[idx].rgba
                idx += 1
                return data
            },
            completion: { ok in
                if ok {
                    PlatformIos.presentShareSheet(url: outURL)
                }
            }
        )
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
                    if self.state.activeFeuillet == nil,
                       let created = self.repo.createFeuillet(
                           title: url.deletingPathExtension().lastPathComponent,
                           widthPx: page.width,
                           heightPx: page.height
                       ) {
                        self.refreshFeuillets()
                        self.openFeuillet(feuilletId: created.id)
                    }
                    _ = self.canvasView?.importImageRgba(page.rgba, width: page.width, height: page.height)
                }
            } else if ext == "png" || ext == "jpg" || ext == "jpeg" {
                if let decoded = PlatformIos.decodeImageRgba(at: url, maxSide: 4096) {
                    if self.state.activeFeuillet == nil,
                       let created = self.repo.createFeuillet(
                           title: url.deletingPathExtension().lastPathComponent,
                           widthPx: decoded.width,
                           heightPx: decoded.height
                       ) {
                        self.refreshFeuillets()
                        self.openFeuillet(feuilletId: created.id)
                    }
                    _ = self.canvasView?.importImageRgba(decoded.rgba, width: decoded.width, height: decoded.height)
                }
            } else {
                self.state.statusMessage = "Format importé : \(url.lastPathComponent)"
            }
        }
    }
}
