import EsquisseEngine
import Foundation

/// Moteur sans écran (rendu jamais initialisé, tout se calcule sur le CPU) pour les feuillets qui ne sont pas ouverts dans la toile : import et export de pages.
/// Ne jamais l'appliquer au feuillet ouvert dans la toile : un document n'est pas ouvert par deux moteurs.
enum HeadlessSheet {
    private static func withDocument<T>(dir: String, width: Int, height: Int, _ body: (OpaquePointer) -> T) -> T? {
        var cfg = es_config(
            budget_bytes: 128 * 1024 * 1024,
            canvas_w: UInt32(max(64, width)),
            canvas_h: UInt32(max(64, height)),
            dp_per_px: 2
        )
        // Le moteur exige un rendu ; sans couche ni es_gl_init, il ne s'en sert pas.
        guard let backend = es_metal_backend_create(nil) else { return nil }
        defer { es_metal_backend_destroy(backend) }
        guard let engine = es_engine_create(&cfg, backend) else { return nil }
        defer { es_engine_destroy(engine) }
        EngineTools.installFonts(documentDir: dir)
        guard dir.withCString({ es_doc_open(engine, $0) }) == 0 else { return nil }
        let result = body(engine)
        guard es_doc_close(engine) == 0 else { return nil }
        return result
    }

    /// Ajoute l'image (RGBA8) en calque au document de `dir`, créé au besoin à la taille de l'image.
    static func importImage(dir: String, rgba: [UInt8], width: Int, height: Int) -> Bool {
        guard width > 0, height > 0, rgba.count >= width * height * 4 else { return false }
        return withDocument(dir: dir, width: width, height: height) { engine in
            rgba.withUnsafeBufferPointer {
                es_import_image(engine, $0.baseAddress, Int32(width), Int32(height), 0)
            } > 0
        } ?? false
    }

    /// Nouveau feuillet contenant l'image ; `nil` sans rien laisser derrière si l'insertion échoue.
    static func createSheet(
        in repo: NotebookRepository,
        carnetId: String = NotebookRepository.defaultCarnetId,
        title: String,
        image: (width: Int, height: Int, rgba: [UInt8]),
        paper: (widthMm: Double, heightMm: Double, dpi: Int)? = nil
    ) -> IosFeuilletMeta? {
        guard let sheet = repo.createFeuillet(
            carnetId: carnetId, title: title, widthPx: image.width, heightPx: image.height, physicalPaper: paper
        ) else { return nil }
        guard importImage(dir: sheet.dirURL.path, rgba: image.rgba, width: image.width, height: image.height) else {
            _ = repo.deleteFeuillet(id: sheet.id)
            return nil
        }
        return sheet
    }

    /// PNG aplati sur le papier, à la taille réelle de la toile.
    static func exportPng(dir: String, width: Int, height: Int, to path: String) -> Bool {
        withDocument(dir: dir, width: width, height: height) { engine in
            path.withCString { es_export_png(engine, $0, 1) } == 0
        } ?? false
    }
}
