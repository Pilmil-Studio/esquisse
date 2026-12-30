import PDFKit
import SwiftUI
import EsquisseShared

/// Point d'entrée unique de l'application iOS / iPadOS (SwiftUI + Compose Multiplatform + Metal).
@main
struct EsquisseApp: App {
    @StateObject private var coordinator = EsquisseIosCoordinator()

    var body: some Scene {
        WindowGroup {
            ZStack {
                ComposeRootView(coordinator: coordinator)
                    .ignoresSafeArea()
                ToolOverlay(tools: coordinator.tools, coordinator: coordinator)
            }
                .onOpenURL { coordinator.openExternal($0) }
                #if DEBUG
                .onAppear { coordinator.prepareCapture(ProcessInfo.processInfo.arguments) }
                #endif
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
    let tools = ToolModel()
    private(set) var currentCarnetId = UserDefaults.standard.string(forKey: EsquisseIosCoordinator.carnetKey)
        ?? NotebookRepository.defaultCarnetId
    private static let carnetKey = "carnet.current"
    private weak var canvasView: MetalCanvasView?
    private let repo = PlatformIos.sharedNotebook
    /// Import ou export de pages en cours sur des feuillets fermés : la toile ne doit pas les ouvrir entre-temps.
    private var busy = false
    private static let pressureKey = "pencil.pressureResponse"
    private static let smoothingKey = "pencil.smoothing"

    init() {
        let defaults = UserDefaults.standard
        if defaults.object(forKey: Self.pressureKey) != nil {
            state.pressureResponse = defaults.float(forKey: Self.pressureKey)
        }
        state.smoothing = defaults.float(forKey: Self.smoothingKey)
        refreshFeuillets()
        if let first = state.feuillets.first {
            state.activeFeuillet = first
            loadSheet(feuilletId: first.id)
        }
        wireTools()
    }

    private func wireTools() {
        tools.onColorPicked = { [weak self] argb in
            guard let self else { return }
            self.state.brushColorArgb = Int32(bitPattern: argb | 0xFF00_0000)
            self.setBrush(
                brushId: self.state.activeBrushId,
                radiusPx: self.state.brushRadiusPx,
                opacity: self.state.brushOpacity,
                colorArgb: self.state.brushColorArgb
            )
        }
        tools.onBrushPicked = { [weak self] id in
            guard let self else { return }
            self.state.activeBrushId = id
            self.setBrush(
                brushId: id,
                radiusPx: self.state.brushRadiusPx,
                opacity: self.state.brushOpacity,
                colorArgb: self.state.brushColorArgb
            )
        }
        tools.onPaperChanged = { [weak self] paper in
            guard let self, let active = self.state.activeFeuillet else { return }
            self.repo.setMetaValues(feuilletId: active.id, paper.metaValues)
        }
        tools.onAnimationChanged = { [weak self] settings in
            guard let self, let active = self.state.activeFeuillet else { return }
            self.repo.setMetaValues(feuilletId: active.id, settings.metaValues)
        }
        tools.onShare = { url in
            PlatformIos.presentShareSheet(url: url)
        }
        tools.onMessage = { [weak self] message in
            self?.state.statusMessage = message
        }
    }

    private func loadSheet(feuilletId: String) {
        tools.loadSheet(meta: repo.metaValues(feuilletId: feuilletId))
    }

    #if DEBUG
    /// Captures de la CI : `-capture gallery` montre la galerie, `-capture <outil>` la toile avec ce panneau.
    func prepareCapture(_ arguments: [String]) {
        guard let flag = arguments.firstIndex(of: "-capture"), arguments.indices.contains(flag + 1) else { return }
        guard let tool = CanvasTool(rawValue: arguments[flag + 1]) else {
            state.activeFeuillet = nil
            return
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) { [weak self] in self?.tools.select(tool) }
    }
    #endif

    // MARK: - Carnets

    func listCarnets() -> [IosCarnetMeta] {
        repo.listCarnets()
    }

    var currentCarnetTitle: String {
        repo.listCarnets().first { $0.id == currentCarnetId }?.title ?? ""
    }

    func selectCarnet(id: String) {
        currentCarnetId = id
        UserDefaults.standard.set(id, forKey: Self.carnetKey)
        refreshFeuillets()
    }

    func createCarnet(title: String) {
        if let id = repo.createCarnet(title: title, firstSheetTitle: L("sheet.default")) {
            selectCarnet(id: id)
        }
    }

    func renameCarnet(id: String, title: String) {
        repo.renameCarnet(id: id, newTitle: title)
    }

    func deleteCarnet(id: String) {
        guard !busy else { return }
        pendingImports.removeAll { item in repo.findFeuillet(id: item.feuilletId)?.carnetId == id }
        if repo.deleteCarnet(id: id), currentCarnetId == id {
            selectCarnet(id: NotebookRepository.defaultCarnetId)
        }
        refreshFeuillets()
    }

    // MARK: - Coffre

    /// Chiffre le carnet sur une file de fond (la dérivation de clé prend du temps), puis propose de partager le coffre.
    func exportVault(carnet: IosCarnetMeta, passphrase: String) {
        guard !busy else { return }
        busy = true
        canvasView?.checkpointDocument()
        let dir = repo.carnetsRootURL.appendingPathComponent(carnet.id, isDirectory: true)
        let name = carnet.title.replacingOccurrences(of: "/", with: "-")
        let output = PlatformIos.temporaryExportURL(fileName: "\(name).pilmil")
        runVault {
            try CarnetVault.export(carnetDir: dir, passphrase: passphrase).write(to: output, options: .atomic)
        } success: { _ in
            PlatformIos.presentShareSheet(url: output)
        }
    }

    func restoreVault(url: URL, passphrase: String) {
        guard !busy else { return }
        busy = true
        let root = repo.carnetsRootURL
        let suffix = L("vault.restored")
        runVault { () -> String in
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
            guard size <= CarnetVault.maxContainerBytes else { throw CarnetVaultError.tooLarge }
            return try CarnetVault.restore(Data(contentsOf: url), passphrase: passphrase, into: root, suffix: suffix)
        } success: { [weak self] id in
            self?.selectCarnet(id: id)
        }
    }

    private func runVault<T>(_ work: @escaping () throws -> T, success: @escaping (T) -> Void) {
        state.statusMessage = L("vault.working")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let result = Result { try work() }
            DispatchQueue.main.async {
                guard let self else { return }
                self.busy = false
                switch result {
                case .success(let value):
                    self.state.statusMessage = nil
                    success(value)
                case .failure(let error):
                    let key: String
                    switch error as? CarnetVaultError {
                    case .wrongPassphrase: key = "vault.wrong"
                    case .tooLarge: key = "vault.tooLarge"
                    case .corrupted: key = "vault.corrupted"
                    default: key = "vault.failed"
                    }
                    self.state.statusMessage = L(key)
                }
            }
        }
    }

    // MARK: - Variantes

    var activeFeuilletId: String? { state.activeFeuillet?.id }

    func variantFamily() -> [IosFeuilletMeta] {
        guard let id = activeFeuilletId else { return [] }
        return repo.variantFamily(of: id)
    }

    func createVariant(step: Int, name: String) {
        guard !busy, let id = activeFeuilletId else { return }
        let created = repo.createVariant(of: id, step: step, name: name) { dir in
            tools.fork(step: step, into: dir)
        }
        if created == nil {
            state.statusMessage = L("error.variant")
        }
        refreshFeuillets()
    }

    private func refreshFeuillets() {
        if !repo.listCarnets().contains(where: { $0.id == currentCarnetId }) {
            currentCarnetId = NotebookRepository.defaultCarnetId
        }
        state.feuillets = repo.listFeuillets().filter { $0.carnetId == currentCarnetId }.map { meta in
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
        applyPencilSettings(to: view)
        tools.attach(view)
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
            carnetId: currentCarnetId,
            title: title,
            widthPx: Int(widthPx),
            heightPx: Int(heightPx)
        ) else {
            return nil
        }
        refreshFeuillets()
        return state.feuillets.first { $0.id == created.id }
    }

    func setPencilSettings(pressureResponse: Float, smoothing: Float) {
        state.pressureResponse = pressureResponse
        state.smoothing = smoothing
        UserDefaults.standard.set(pressureResponse, forKey: Self.pressureKey)
        UserDefaults.standard.set(smoothing, forKey: Self.smoothingKey)
        if let view = canvasView {
            applyPencilSettings(to: view)
        }
    }

    private func applyPencilSettings(to view: MetalCanvasView) {
        // Même courbe que sur Android (module partagé).
        let curve = PressureCurve.companion.of(x: 0.5, y: state.pressureResponse, minP: 0, maxP: 1)
        view.pressureCurve = { curve.apply(p: $0) }
        view.setStabilization(state.smoothing)
    }

    func openFeuillet(feuilletId: String) {
        guard !busy, let meta = repo.findFeuillet(id: feuilletId) else { return }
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
        loadSheet(feuilletId: meta.id)
        canvasView?.openDocument(dir: meta.dirURL.path, widthPx: meta.widthPx, heightPx: meta.heightPx)
    }

    func renameFeuillet(feuilletId: String, newTitle: String) {
        _ = repo.renameFeuillet(id: feuilletId, newTitle: newTitle)
        refreshFeuillets()
    }

    func deleteFeuillet(feuilletId: String) {
        guard !busy else { return }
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
            exportPdf(from: view, baseName: baseName, wholeNotebook: false)
        case "pdf-carnet":
            exportPdf(from: view, baseName: "\(baseName)-carnet", wholeNotebook: true)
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

    private func importIntoActiveFeuillet(title: String, image: (width: Int, height: Int, rgba: [UInt8])) -> Bool {
        guard let active = state.activeFeuillet else { return false }
        pendingImports.append(
            PendingImport(feuilletId: active.id, width: image.width, height: image.height, rgba: image.rgba)
        )
        runPendingImports()
        return true
    }

    private func runPendingImports() {
        guard let active = state.activeFeuillet, let view = canvasView,
              view.isDocumentReady, view.documentDir == active.dirPath else { return }
        let ready = pendingImports.filter { $0.feuilletId == active.id }
        pendingImports.removeAll { $0.feuilletId == active.id }
        for item in ready where !view.importImageRgba(item.rgba, width: item.width, height: item.height) {
            state.statusMessage = L("import.failed")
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
            self.importFile(url, asNewSheet: false)
        }
    }

    /// Fichier reçu de l'app Fichiers ou d'une autre appli : toujours dans un nouveau feuillet.
    func openExternal(_ url: URL) {
        guard url.isFileURL else { return }
        guard !busy else {
            state.statusMessage = Self.busyMessage
            return
        }
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let received = try? ReceivedFile(url) else {
            state.statusMessage = String(format: L("import.cannotOpen"), url.lastPathComponent)
            return
        }
        importFile(received.copy, asNewSheet: true) { received.finish(imported: $0) }
    }

    private static var busyMessage: String { L("import.busy") }

    /// `completion` est appelé une fois le fichier entièrement lu, avec vrai si un feuillet l'a reçu.
    private func importFile(_ url: URL, asNewSheet: Bool, completion: @escaping (Bool) -> Void = { _ in }) {
        guard !busy else {
            state.statusMessage = Self.busyMessage
            completion(false)
            return
        }
        state.statusMessage = nil
        let ext = url.pathExtension.lowercased()
        let title = url.deletingPathExtension().lastPathComponent
        var imported = false
        switch ext {
        case "ora", "psd":
            if let created = repo.createFeuillet(carnetId: currentCarnetId, title: title, widthPx: 2048, heightPx: 2048) {
                let rc = IosEngineFiles.shared.importDocument(
                    srcPath: url.path,
                    destDir: created.dirURL.path,
                    canvasMaxSide: 4096
                )
                if rc == 0 {
                    refreshFeuillets()
                    openFeuillet(feuilletId: created.id)
                    imported = true
                } else {
                    _ = repo.deleteFeuillet(id: created.id)
                    state.statusMessage = String(format: L("import.failedFormat"), ext.uppercased())
                }
            } else {
                state.statusMessage = L("import.failed")
            }
        case "pdf":
            importPdf(url, title: title, asNewSheet: asNewSheet, completion: completion)
            return
        case "png", "jpg", "jpeg":
            if let decoded = PlatformIos.decodeImageRgba(at: url, maxSide: 4096) {
                imported = importImage(title: title, image: decoded, asNewSheet: asNewSheet)
            } else {
                state.statusMessage = String(format: L("import.badImage"), url.lastPathComponent)
            }
        case "abr":
            state.statusMessage = L("import.abr")
        default:
            state.statusMessage = String(format: L("import.unsupported"), url.lastPathComponent)
        }
        completion(imported)
    }

    /// Nouveau feuillet : l'image y est insérée tout de suite, le résultat rendu est celui de l'insertion (il décide
    /// du sort du fichier reçu). Ajout au feuillet ouvert (sélecteur de l'appli seulement) : mis en file pour la toile.
    private func importImage(
        title: String,
        image: (width: Int, height: Int, rgba: [UInt8]),
        asNewSheet: Bool,
        paper: (widthMm: Double, heightMm: Double, dpi: Int)? = nil
    ) -> Bool {
        if !asNewSheet, state.activeFeuillet != nil {
            return importIntoActiveFeuillet(title: title, image: image)
        }
        guard let created = HeadlessSheet.createSheet(
            in: repo, carnetId: currentCarnetId, title: title, image: image, paper: paper
        ) else {
            state.statusMessage = L("import.failed")
            return false
        }
        refreshFeuillets()
        openFeuillet(feuilletId: created.id)
        return true
    }

    /// Une page : comme une image. Plusieurs pages : un feuillet par page, puis ouverture de la première.
    private func importPdf(_ url: URL, title: String, asNewSheet: Bool, completion: @escaping (Bool) -> Void) {
        guard let document = PDFDocument(url: url), !document.isLocked, document.pageCount > 0 else {
            state.statusMessage = String(format: L("pdf.protected"), url.lastPathComponent)
            completion(false)
            return
        }
        let total = document.pageCount
        if total == 1 {
            guard let page = PdfPages.render(document, pageIndex: 0) else {
                state.statusMessage = String(format: L("pdf.unreadable"), url.lastPathComponent)
                completion(false)
                return
            }
            completion(importImage(
                title: title, image: (page.width, page.height, page.rgba), asNewSheet: asNewSheet, paper: page.paper
            ))
            return
        }
        busy = true
        let carnetId = currentCarnetId
        let count = min(total, PdfPages.maxImportedPages)
        state.statusMessage = String(format: L("pdf.importing"), count)
        let repo = self.repo
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            var firstId: String?
            var imported = 0
            for index in 0..<count {
                let ok: Bool = autoreleasepool {
                    guard let page = PdfPages.render(document, pageIndex: index) else { return false }
                    let created = DispatchQueue.main.sync {
                        repo.createFeuillet(
                            carnetId: carnetId,
                            title: String(format: L("pdf.pageTitle"), title, index + 1),
                            widthPx: page.width,
                            heightPx: page.height,
                            physicalPaper: page.paper
                        )
                    }
                    guard let sheet = created else { return false }
                    guard HeadlessSheet.importImage(
                        dir: sheet.dirURL.path, rgba: page.rgba, width: page.width, height: page.height
                    ) else {
                        DispatchQueue.main.sync { _ = repo.deleteFeuillet(id: sheet.id) }
                        return false
                    }
                    if firstId == nil { firstId = sheet.id }
                    return true
                }
                if ok { imported += 1 }
            }
            DispatchQueue.main.async {
                // L'original n'est retiré que si toutes les pages ont été importées.
                completion(imported == total)
                guard let self else { return }
                self.busy = false
                self.refreshFeuillets()
                if let firstId {
                    self.openFeuillet(feuilletId: firstId)
                }
                if imported == total {
                    self.state.statusMessage = String(format: L("pdf.imported"), imported)
                } else {
                    self.state.statusMessage = String(format: L("pdf.importedOf"), imported, total)
                }
            }
        }
    }

    private func exportPdf(from view: MetalCanvasView, baseName: String, wholeNotebook: Bool) {
        guard !busy, let active = state.activeFeuillet else { return }
        let folder = FileManager.default.temporaryDirectory
            .appendingPathComponent("pdf-\(UUID().uuidString)", isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let activePng = folder.appendingPathComponent("toile.png").path
        guard view.exportPng(to: activePng, withPaper: true) else {
            state.statusMessage = L("pdf.exportFailed")
            return
        }
        var sheets = repo.feuillets(carnetId: active.carnetId)
        if !wholeNotebook {
            sheets = sheets.filter { $0.id == active.id }
        }
        let output = PlatformIos.temporaryExportURL(fileName: "\(baseName).pdf")
        busy = true
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            var sources: [PdfPages.Source] = []
            var complete = true
            for (index, sheet) in sheets.enumerated() {
                if sheet.id == active.id {
                    sources.append(PdfPages.Source(pngPath: activePng, paperMm: sheet.physicalPaperMm))
                    continue
                }
                let png = folder.appendingPathComponent("page-\(index).png").path
                if HeadlessSheet.exportPng(dir: sheet.dirURL.path, width: sheet.widthPx, height: sheet.heightPx, to: png) {
                    sources.append(PdfPages.Source(pngPath: png, paperMm: sheet.physicalPaperMm))
                } else {
                    complete = false
                }
            }
            let written = complete && PdfPages.write(sources, to: output)
            try? FileManager.default.removeItem(at: folder)
            DispatchQueue.main.async {
                guard let self else { return }
                self.busy = false
                if written {
                    PlatformIos.presentShareSheet(url: output)
                } else {
                    self.state.statusMessage = L("pdf.exportFailed")
                }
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
