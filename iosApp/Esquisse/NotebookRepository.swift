import Foundation

/// Métadonnées d'un feuillet compatible avec le format `meta.json` Android (`LibraryRepository`).
struct IosFeuilletMeta {
    let id: String
    let carnetId: String
    var title: String
    var paperColorArgb: Int64
    var gridType: Int
    var widthPx: Int
    var heightPx: Int
    let createdAtMs: Int64
    var updatedAtMs: Int64
    let dirURL: URL
    /// Format papier physique (clé Android `physicalPaper`), en millimètres.
    var physicalPaperMm: (width: Double, height: Double)? = nil
}

/// Carnet (dossier `<carnetId>/meta.json`), mêmes clés qu'Android.
struct IosCarnetMeta: Identifiable, Equatable {
    let id: String
    var title: String
    let createdAtMs: Int64
    var sheetCount: Int
}

/// Gestionnaire hors ligne des carnets et feuillets sous `<Documents>/carnets/<carnet>/<feuillet>/`.
final class NotebookRepository {
    private let fileManager = FileManager.default
    let carnetsRootURL: URL

    init(rootURL: URL? = nil) {
        let base = rootURL ?? fileManager.urls(for: .documentDirectory, in: .userDomainMask).first!
        self.carnetsRootURL = base.appendingPathComponent("carnets", isDirectory: true)
        try? fileManager.createDirectory(at: carnetsRootURL, withIntermediateDirectories: true)
        ensureDefaultNotebook()
    }

    private func nowMs() -> Int64 {
        Int64((Date().timeIntervalSince1970 * 1000.0).rounded())
    }

    private func ensureDefaultNotebook() {
        let defaultCarnet = carnetsRootURL.appendingPathComponent("carnet-defaut", isDirectory: true)
        if !fileManager.fileExists(atPath: defaultCarnet.path) {
            try? fileManager.createDirectory(at: defaultCarnet, withIntermediateDirectories: true)
            let now = nowMs()
            let carnetMeta: [String: Any] = [
                "id": "carnet-defaut",
                "title": "Mon carnet",
                "coverColorArgb": 0xFFD9CDBA,
                "createdAtMs": now,
                "updatedAtMs": now,
            ]
            writeJson(carnetMeta, to: defaultCarnet.appendingPathComponent("meta.json"))
        }
        if listFeuillets().isEmpty {
            _ = createFeuillet(carnetId: "carnet-defaut", title: "Feuillet 1", widthPx: 2048, heightPx: 2048)
        }
    }

    // MARK: - Carnets

    static let defaultCarnetId = "carnet-defaut"

    /// Carnets dans l'ordre de création.
    func listCarnets() -> [IosCarnetMeta] {
        directories(in: carnetsRootURL).map { dir in
            let dict = readJson(dir.appendingPathComponent("meta.json")) ?? [:]
            return IosCarnetMeta(
                id: dir.lastPathComponent,
                title: (dict["title"] as? String) ?? dir.lastPathComponent,
                createdAtMs: (dict["createdAtMs"] as? NSNumber)?.int64Value ?? 0,
                sheetCount: directories(in: dir).count
            )
        }
        .sorted { ($0.createdAtMs, $0.id) < ($1.createdAtMs, $1.id) }
    }

    /// Crée un carnet et son premier feuillet. Renvoie l'identifiant du carnet.
    func createCarnet(title: String, firstSheetTitle: String) -> String? {
        let trimmed = title.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }
        let id = "carnet-\(UUID().uuidString.prefix(8).lowercased())"
        let dir = carnetsRootURL.appendingPathComponent(id, isDirectory: true)
        do {
            try fileManager.createDirectory(at: dir, withIntermediateDirectories: true)
        } catch {
            return nil
        }
        let now = nowMs()
        writeJson(
            ["id": id, "title": trimmed, "coverColorArgb": 0xFFD9CDBA, "createdAtMs": now, "updatedAtMs": now],
            to: dir.appendingPathComponent("meta.json")
        )
        _ = createFeuillet(carnetId: id, title: firstSheetTitle)
        return id
    }

    @discardableResult
    func renameCarnet(id: String, newTitle: String) -> Bool {
        let trimmed = newTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        let url = carnetsRootURL.appendingPathComponent(id, isDirectory: true).appendingPathComponent("meta.json")
        guard !trimmed.isEmpty, var dict = readJson(url) else { return false }
        dict["title"] = trimmed
        dict["updatedAtMs"] = nowMs()
        writeJson(dict, to: url)
        return true
    }

    /// Supprime le carnet et ses feuillets. Le carnet par défaut est recréé au lancement : il n'est pas supprimable.
    @discardableResult
    func deleteCarnet(id: String) -> Bool {
        guard id != Self.defaultCarnetId, listCarnets().contains(where: { $0.id == id }) else { return false }
        do {
            try fileManager.removeItem(at: carnetsRootURL.appendingPathComponent(id, isDirectory: true))
            return true
        } catch {
            return false
        }
    }

    // MARK: - Feuillets

    /// Clés libres de `meta.json` (variantes, grain du papier…), lues et fusionnées sans toucher aux autres.
    func metaValues(feuilletId: String) -> [String: Any] {
        guard let meta = findFeuillet(id: feuilletId) else { return [:] }
        return readJson(meta.dirURL.appendingPathComponent("meta.json")) ?? [:]
    }

    @discardableResult
    func setMetaValues(feuilletId: String, _ values: [String: Any]) -> Bool {
        guard var meta = findFeuillet(id: feuilletId) else { return false }
        if let color = (values["paperColorArgb"] as? NSNumber)?.int64Value { meta.paperColorArgb = color }
        if let grid = (values["gridType"] as? NSNumber)?.intValue { meta.gridType = grid }
        meta.updatedAtMs = nowMs()
        var extra = values
        extra["paperColorArgb"] = nil
        extra["gridType"] = nil
        writeFeuilletMeta(meta, extra: extra)
        return true
    }

    // MARK: - Variantes

    /// Variante du feuillet à l'étape `step`. `write` produit le document dans un dossier masqué, publié seulement
    /// s'il est complet. Clés `parentId`, `forkStep`, `branchName` comme Android.
    func createVariant(
        of sourceId: String,
        step: Int,
        name: String,
        write: (URL) -> Bool
    ) -> IosFeuilletMeta? {
        guard let source = findFeuillet(id: sourceId) else { return nil }
        let carnetDir = source.dirURL.deletingLastPathComponent()
        let id = "feuillet-\(UUID().uuidString.prefix(8).lowercased())"
        let draft = carnetDir.appendingPathComponent(".brouillon-\(id)", isDirectory: true)
        let target = carnetDir.appendingPathComponent(id, isDirectory: true)
        defer { try? fileManager.removeItem(at: draft) }
        do {
            try fileManager.createDirectory(at: draft, withIntermediateDirectories: true)
            guard write(draft) else { return nil }
            var dict = readJson(source.dirURL.appendingPathComponent("meta.json")) ?? [:]
            let now = nowMs()
            let branch = String(name.trimmingCharacters(in: .whitespacesAndNewlines).prefix(60))
            dict["id"] = id
            dict["title"] = branch.isEmpty ? source.title : "\(source.title) · \(branch)"
            dict["widthPx"] = source.widthPx
            dict["heightPx"] = source.heightPx
            dict["createdAtMs"] = now
            dict["updatedAtMs"] = now
            dict["parentId"] = sourceId
            dict["forkStep"] = max(0, step)
            dict["branchName"] = branch.isEmpty ? nil : branch
            writeJson(dict, to: draft.appendingPathComponent("meta.json"))
            try fileManager.moveItem(at: draft, to: target)
        } catch {
            return nil
        }
        return findFeuillet(id: id)
    }

    /// Feuillet d'origine et variantes (et variantes de variantes) de la même famille, par date de création.
    func variantFamily(of feuilletId: String) -> [IosFeuilletMeta] {
        guard let start = findFeuillet(id: feuilletId) else { return [] }
        let sheets = feuillets(carnetId: start.carnetId)
        var parents: [String: String] = [:]
        for sheet in sheets {
            if let parent = readJson(sheet.dirURL.appendingPathComponent("meta.json"))?["parentId"] as? String {
                parents[sheet.id] = parent
            }
        }
        let known = Set(sheets.map(\.id))
        func root(_ id: String) -> String {
            var current = id
            var seen: Set<String> = [id]
            while let parent = parents[current], known.contains(parent), seen.insert(parent).inserted {
                current = parent
            }
            return current
        }
        let family = root(feuilletId)
        return sheets.filter { root($0.id) == family }
    }

    private func directories(in url: URL) -> [URL] {
        let items = (try? fileManager.contentsOfDirectory(
            at: url,
            includingPropertiesForKeys: [.isDirectoryKey],
            options: [.skipsHiddenFiles]
        )) ?? []
        return items.filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true }
    }

    private func readJson(_ url: URL) -> [String: Any]? {
        guard let data = try? Data(contentsOf: url) else { return nil }
        return (try? JSONSerialization.jsonObject(with: data)) as? [String: Any]
    }

    func listFeuillets() -> [IosFeuilletMeta] {
        guard let carnetDirs = try? fileManager.contentsOfDirectory(
            at: carnetsRootURL,
            includingPropertiesForKeys: [.isDirectoryKey],
            options: [.skipsHiddenFiles]
        ) else {
            return []
        }

        var result: [IosFeuilletMeta] = []
        for carnetDir in carnetDirs {
            guard (try? carnetDir.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
            let carnetId = carnetDir.lastPathComponent
            guard let sheetDirs = try? fileManager.contentsOfDirectory(
                at: carnetDir,
                includingPropertiesForKeys: [.isDirectoryKey],
                options: [.skipsHiddenFiles]
            ) else {
                continue
            }
            for sheetDir in sheetDirs {
                guard (try? sheetDir.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
                result.append(readFeuilletMeta(dirURL: sheetDir, carnetId: carnetId))
            }
        }
        return result.sorted { $0.updatedAtMs > $1.updatedAtMs }
    }

    /// Feuillets d'un carnet dans l'ordre de création (ordre des pages à l'export).
    func feuillets(carnetId: String) -> [IosFeuilletMeta] {
        listFeuillets()
            .filter { $0.carnetId == carnetId }
            .sorted { ($0.createdAtMs, $0.id) < ($1.createdAtMs, $1.id) }
    }

    func findFeuillet(id: String) -> IosFeuilletMeta? {
        listFeuillets().first { $0.id == id }
    }

    func createFeuillet(
        carnetId: String = "carnet-defaut",
        title: String,
        widthPx: Int = 2048,
        heightPx: Int = 2048,
        physicalPaper: (widthMm: Double, heightMm: Double, dpi: Int)? = nil
    ) -> IosFeuilletMeta? {
        let carnetDir = carnetsRootURL.appendingPathComponent(carnetId, isDirectory: true)
        try? fileManager.createDirectory(at: carnetDir, withIntermediateDirectories: true)

        let id = "feuillet-\(UUID().uuidString.prefix(8).lowercased())"
        let dirURL = carnetDir.appendingPathComponent(id, isDirectory: true)
        do {
            try fileManager.createDirectory(at: dirURL, withIntermediateDirectories: true)
        } catch {
            return nil
        }

        let now = nowMs()
        let meta = IosFeuilletMeta(
            id: id,
            carnetId: carnetId,
            title: title.isEmpty ? "Feuillet" : title,
            paperColorArgb: 0xFFF7F4EE,
            gridType: 0,
            widthPx: max(64, widthPx),
            heightPx: max(64, heightPx),
            createdAtMs: now,
            updatedAtMs: now,
            dirURL: dirURL
        )
        var extra: [String: Any] = [:]
        if let paper = physicalPaper {
            extra["physicalPaper"] = ["widthMm": paper.widthMm, "heightMm": paper.heightMm, "dpi": paper.dpi] as [String: Any]
        }
        writeFeuilletMeta(meta, extra: extra)
        return findFeuillet(id: id) ?? meta
    }

    @discardableResult
    func renameFeuillet(id: String, newTitle: String) -> Bool {
        let trimmed = newTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, var meta = findFeuillet(id: id) else { return false }
        meta.title = trimmed
        meta.updatedAtMs = nowMs()
        writeFeuilletMeta(meta)
        return true
    }

    @discardableResult
    func deleteFeuillet(id: String) -> Bool {
        guard let meta = findFeuillet(id: id) else { return false }
        let removed = readJson(meta.dirURL.appendingPathComponent("meta.json")) ?? [:]
        do {
            try fileManager.removeItem(at: meta.dirURL)
            for sheet in feuillets(carnetId: meta.carnetId) {
                let url = sheet.dirURL.appendingPathComponent("meta.json")
                guard var dict = readJson(url), dict["parentId"] as? String == id else { continue }
                dict["parentId"] = removed["parentId"]
                dict["forkStep"] = removed["parentId"] == nil ? 0 : (removed["forkStep"] ?? 0)
                writeJson(dict, to: url)
            }
            if listFeuillets().isEmpty {
                _ = createFeuillet(carnetId: "carnet-defaut", title: "Feuillet 1", widthPx: 2048, heightPx: 2048)
            }
            return true
        } catch {
            return false
        }
    }

    func touchFeuillet(id: String) {
        guard var meta = findFeuillet(id: id) else { return }
        meta.updatedAtMs = nowMs()
        writeFeuilletMeta(meta)
    }

    /// Aligne `meta.json` sur la taille réelle de la toile ; vrai si elle a changé.
    @discardableResult
    func updateFeuilletSize(id: String, widthPx: Int, heightPx: Int) -> Bool {
        guard var meta = findFeuillet(id: id), meta.widthPx != widthPx || meta.heightPx != heightPx else { return false }
        meta.widthPx = widthPx
        meta.heightPx = heightPx
        writeFeuilletMeta(meta)
        return true
    }

    private func readFeuilletMeta(dirURL: URL, carnetId: String) -> IosFeuilletMeta {
        let id = dirURL.lastPathComponent
        let metaURL = dirURL.appendingPathComponent("meta.json")
        let fallbackNow = nowMs()
        guard let data = try? Data(contentsOf: metaURL),
              let dict = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else {
            return IosFeuilletMeta(
                id: id,
                carnetId: carnetId,
                title: id,
                paperColorArgb: 0xFFF7F4EE,
                gridType: 0,
                widthPx: 2048,
                heightPx: 2048,
                createdAtMs: fallbackNow,
                updatedAtMs: fallbackNow,
                dirURL: dirURL
            )
        }

        return IosFeuilletMeta(
            id: (dict["id"] as? String) ?? id,
            carnetId: carnetId,
            title: (dict["title"] as? String) ?? id,
            paperColorArgb: (dict["paperColorArgb"] as? NSNumber)?.int64Value ?? 0xFFF7F4EE,
            gridType: (dict["gridType"] as? NSNumber)?.intValue ?? 0,
            widthPx: Self.side(dict["widthPx"]),
            heightPx: Self.side(dict["heightPx"]),
            createdAtMs: (dict["createdAtMs"] as? NSNumber)?.int64Value ?? fallbackNow,
            updatedAtMs: (dict["updatedAtMs"] as? NSNumber)?.int64Value ?? fallbackNow,
            dirURL: dirURL,
            physicalPaperMm: Self.physicalPaperMm(dict)
        )
    }

    /// Côté de toile lu sur disque : une valeur absurde ferait échouer la conversion en `Int32`.
    private static func side(_ value: Any?) -> Int {
        guard let side = (value as? NSNumber)?.intValue, (1...32_768).contains(side) else { return 2048 }
        return side
    }

    private static func physicalPaperMm(_ dict: [String: Any]) -> (width: Double, height: Double)? {
        guard let paper = dict["physicalPaper"] as? [String: Any],
              let w = (paper["widthMm"] as? NSNumber)?.doubleValue,
              let h = (paper["heightMm"] as? NSNumber)?.doubleValue,
              w > 0, h > 0 else { return nil }
        return (w, h)
    }

    /// Ne remplace que les clés gérées ici : un feuillet venu d'Android garde variantes, verrous, animation, papier.
    /// Un `meta.json` illisible n'est pas écrasé.
    private func writeFeuilletMeta(_ meta: IosFeuilletMeta, extra: [String: Any] = [:]) {
        let url = meta.dirURL.appendingPathComponent("meta.json")
        var dict: [String: Any] = [:]
        if fileManager.fileExists(atPath: url.path) {
            guard let data = try? Data(contentsOf: url),
                  let existing = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else { return }
            dict = existing
        }
        let known: [String: Any] = [
            "id": meta.id,
            "title": meta.title,
            "paperColorArgb": meta.paperColorArgb,
            "gridType": meta.gridType,
            "widthPx": meta.widthPx,
            "heightPx": meta.heightPx,
            "createdAtMs": meta.createdAtMs,
            "updatedAtMs": meta.updatedAtMs,
        ]
        dict.merge(known) { _, new in new }
        dict.merge(extra) { _, new in new }
        writeJson(dict, to: url)
    }

    private func writeJson(_ dict: [String: Any], to url: URL) {
        guard let data = try? JSONSerialization.data(withJSONObject: dict, options: [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]) else {
            return
        }
        try? data.write(to: url, options: .atomic)
    }
}

/// Fichier reçu d'une autre appli : lu depuis une copie temporaire, libérée par `finish`.
struct ReceivedFile {
    let copy: URL
    private let folder: URL
    /// Original déposé par le système dans l'Inbox privée de l'appli ; `nil` pour un fichier de l'utilisateur.
    private let inboxOriginal: URL?

    init(_ url: URL, documents: URL? = nil) throws {
        let fileManager = FileManager.default
        let root = documents ?? fileManager.urls(for: .documentDirectory, in: .userDomainMask)[0]
        // Chemin complet : un dossier de l'utilisateur nommé « Inbox » ne doit jamais être vidé.
        let inbox = root.appendingPathComponent("Inbox", isDirectory: true).resolvingSymlinksInPath().path
        let parent = url.resolvingSymlinksInPath().deletingLastPathComponent().path
        inboxOriginal = parent == inbox ? url : nil
        folder = fileManager.temporaryDirectory
            .appendingPathComponent("ouverture-\(UUID().uuidString)", isDirectory: true)
        copy = folder.appendingPathComponent(url.lastPathComponent)
        do {
            try fileManager.createDirectory(at: folder, withIntermediateDirectories: true)
            try fileManager.copyItem(at: url, to: copy)
        } catch {
            try? fileManager.removeItem(at: folder)
            throw error
        }
    }

    /// À appeler une fois la lecture terminée. L'original n'est retiré de l'Inbox que si l'import a réussi.
    func finish(imported: Bool) {
        try? FileManager.default.removeItem(at: folder)
        if imported, let original = inboxOriginal {
            try? FileManager.default.removeItem(at: original)
        }
    }
}
