import CommonCrypto
import CryptoKit
import Foundation
import zlib

enum CarnetVaultError: Error, Equatable {
    case shortPassphrase
    case tooLarge
    case wrongPassphrase
    case corrupted
    case io
}

/// Conteneur `.pilmil` v1, identique à pilmil-core : « PILMIL », version, sel (16), itérations PBKDF2 (4, grand-boutiste),
/// nonce (12), puis AES-256-GCM de la charge utile compressée en GZIP, « PILMIL » + version en données associées.
enum PilmilContainer {
    static let iterations: UInt32 = 600_000
    static let maxPayload = 50 * 1024 * 1024
    private static let magic = Array("PILMIL".utf8)
    private static let header = 6 + 1 + 16 + 4 + 12

    static func seal(_ payload: Data, passphrase: String, iterations: UInt32 = PilmilContainer.iterations) throws -> Data {
        let salt = randomBytes(16)
        let key = try deriveKey(passphrase, salt: salt, iterations: iterations)
        let nonce = AES.GCM.Nonce()
        guard let box = try? AES.GCM.seal(try gzip(payload), using: key, nonce: nonce, authenticating: magic + [1]) else {
            throw CarnetVaultError.io
        }
        var out = Data(magic + [1] + salt)
        out.append(contentsOf: withUnsafeBytes(of: iterations.bigEndian, Array.init))
        out.append(contentsOf: nonce)
        out.append(box.ciphertext)
        out.append(box.tag)
        return out
    }

    static func open(_ container: Data, passphrase: String) throws -> Data {
        let bytes = [UInt8](container)
        guard bytes.count >= header + 16, Array(bytes[0..<6]) == magic, bytes[6] == 1 else {
            throw CarnetVaultError.corrupted
        }
        let count = bytes[23..<27].reduce(UInt32(0)) { $0 << 8 | UInt32($1) }
        guard (1_000...2_000_000).contains(count) else { throw CarnetVaultError.corrupted }
        let key = try deriveKey(passphrase, salt: Array(bytes[7..<23]), iterations: count)
        let compressed: Data
        do {
            let box = try AES.GCM.SealedBox(
                nonce: AES.GCM.Nonce(data: bytes[27..<39]),
                ciphertext: bytes[header..<(bytes.count - 16)],
                tag: bytes[(bytes.count - 16)...]
            )
            compressed = try AES.GCM.open(box, using: key, authenticating: magic + [1])
        } catch {
            throw CarnetVaultError.wrongPassphrase
        }
        return try gunzip(compressed, limit: maxPayload)
    }

    private static func randomBytes(_ count: Int) -> [UInt8] {
        var generator = SystemRandomNumberGenerator()
        return (0..<count).map { _ in UInt8.random(in: .min ... .max, using: &generator) }
    }

    private static func deriveKey(_ passphrase: String, salt: [UInt8], iterations: UInt32) throws -> SymmetricKey {
        var key = [UInt8](repeating: 0, count: 32)
        let status = CCKeyDerivationPBKDF(
            CCPBKDFAlgorithm(kCCPBKDF2), passphrase, passphrase.utf8.count, salt, salt.count,
            CCPseudoRandomAlgorithm(kCCPRFHmacAlgSHA256), iterations, &key, key.count
        )
        guard status == kCCSuccess else { throw CarnetVaultError.io }
        return SymmetricKey(data: key)
    }

    static func gzip(_ data: Data) throws -> Data {
        try stream(data, limit: Int.max, deflating: true)
    }

    static func gunzip(_ data: Data, limit: Int) throws -> Data {
        try stream(data, limit: limit, deflating: false)
    }

    private static func stream(_ data: Data, limit: Int, deflating: Bool) throws -> Data {
        var z = z_stream()
        let size = Int32(MemoryLayout<z_stream>.size)
        let started = deflating
            ? deflateInit2_(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 31, 8, Z_DEFAULT_STRATEGY, ZLIB_VERSION, size)
            : inflateInit2_(&z, 31, ZLIB_VERSION, size)
        guard started == Z_OK else { throw CarnetVaultError.io }
        defer { _ = deflating ? deflateEnd(&z) : inflateEnd(&z) }

        var input = [UInt8](data)
        var chunk = [UInt8](repeating: 0, count: 64 * 1024)
        var out = Data()
        try input.withUnsafeMutableBufferPointer { source in
            z.next_in = source.baseAddress
            z.avail_in = uInt(source.count)
            var status = Z_OK
            while status != Z_STREAM_END {
                status = chunk.withUnsafeMutableBufferPointer { target -> Int32 in
                    z.next_out = target.baseAddress
                    z.avail_out = uInt(target.count)
                    return deflating ? deflate(&z, Z_FINISH) : inflate(&z, Z_NO_FLUSH)
                }
                guard status == Z_OK || status == Z_STREAM_END else { throw CarnetVaultError.corrupted }
                let produced = chunk.count - Int(z.avail_out)
                guard out.count + produced <= limit else { throw CarnetVaultError.tooLarge }
                out.append(contentsOf: chunk[0..<produced])
                if status != Z_STREAM_END && produced == 0 && z.avail_in == 0 { throw CarnetVaultError.corrupted }
            }
        }
        return out
    }
}

/// Sauvegarde et restauration d'un carnet entier, mêmes charge utile, liste blanche et limites qu'Android
/// (`CarnetBackupVault`) : un coffre écrit sur une plateforme se restaure sur l'autre.
enum CarnetVault {
    static let minPassphrase = 8
    static let maxRawBytes = 35 * 1024 * 1024
    static let maxContainerBytes = 60 * 1024 * 1024
    private static let sheetFiles: Set<String> = [
        "meta.json", "thumb.png", "state.bin", "tiles.pack", "journal.bin", "undo.pack", "flat-swatches.json",
        "reference.jpg", "export-regions.json", "visibility-compositions.json", "variant-board.json",
    ]
    private static let carnetFiles: Set<String> = ["export-recipes.json"]
    private static let receiptSecrets: Set<String> = ["p12", "pfx", "jks", "keystore", "pem", "key"]

    static func isAllowed(_ path: String) -> Bool {
        if path.contains("\\") || path.contains("\0") || path.hasPrefix("/") { return false }
        if carnetFiles.contains(path) { return true }
        let parts = path.split(separator: "/", omittingEmptySubsequences: false).map(String.init)
        guard parts.count >= 2, let last = parts.last, !last.hasSuffix(".tmp") else { return false }
        let selection = parts.count == 3 && parts[1] == "named-selections"
            && parts[2].range(of: "^[A-Za-z0-9_.!~'()*%-]{1,251}\\.sel$", options: .regularExpression) != nil
        for (index, part) in parts.enumerated() {
            if part.isEmpty || part == "." || part == ".." { return false }
            if part.hasPrefix("."), !(selection && index == 2) { return false }
        }
        guard parts[0].range(of: "^[A-Za-z0-9][A-Za-z0-9_-]{0,127}$", options: .regularExpression) != nil else {
            return false
        }
        if parts.count == 2 { return sheetFiles.contains(parts[1]) }
        if parts[1] == "assets" { return true }
        if parts[1] == "proof_receipts" {
            return !receiptSecrets.contains((last as NSString).pathExtension.lowercased())
        }
        return selection
    }

    static func export(carnetDir: URL, passphrase: String, iterations: UInt32 = PilmilContainer.iterations) throws -> Data {
        guard passphrase.count >= minPassphrase else { throw CarnetVaultError.shortPassphrase }
        let manager = FileManager.default
        guard let walker = manager.enumerator(atPath: carnetDir.path) else { throw CarnetVaultError.io }
        var paths: [String] = []
        while let path = walker.nextObject() as? String {
            if walker.fileAttributes?[.type] as? FileAttributeType == .typeRegular, isAllowed(path) {
                paths.append(path)
            }
        }
        var total = 0
        var files: [[String: String]] = []
        for path in paths.sorted() {
            guard let data = try? Data(contentsOf: carnetDir.appendingPathComponent(path)) else {
                throw CarnetVaultError.io
            }
            total += data.count
            guard total <= maxRawBytes else { throw CarnetVaultError.tooLarge }
            files.append(["path": path, "data": data.base64EncodedString()])
        }
        let meta = (try? Data(contentsOf: carnetDir.appendingPathComponent("meta.json")))
            .flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] } ?? [:]
        let id = carnetDir.lastPathComponent
        let payload: [String: Any] = [
            "format": "esquisse-carnet",
            "version": 1,
            "carnet": [
                "id": id,
                "title": meta["title"] as? String ?? id,
                "coverColorArgb": meta["coverColorArgb"] as? NSNumber ?? -2_503_238,
                "createdAtMs": meta["createdAtMs"] as? NSNumber ?? 0,
                "updatedAtMs": meta["updatedAtMs"] as? NSNumber ?? 0,
            ] as [String: Any],
            "files": files,
        ]
        let json = try JSONSerialization.data(withJSONObject: payload, options: [.withoutEscapingSlashes])
        guard json.count <= PilmilContainer.maxPayload else { throw CarnetVaultError.tooLarge }
        return try PilmilContainer.seal(json, passphrase: passphrase, iterations: iterations)
    }

    /// Restaure dans un **nouveau** carnet, jamais par-dessus un existant. Renvoie son identifiant.
    static func restore(_ container: Data, passphrase: String, into root: URL, suffix: String) throws -> String {
        guard !passphrase.isEmpty else { throw CarnetVaultError.wrongPassphrase }
        guard container.count <= maxContainerBytes else { throw CarnetVaultError.tooLarge }
        let json = try PilmilContainer.open(container, passphrase: passphrase)
        guard let payload = (try? JSONSerialization.jsonObject(with: json)) as? [String: Any],
              payload["format"] as? String == "esquisse-carnet",
              (payload["version"] as? NSNumber)?.intValue == 1,
              let carnet = payload["carnet"] as? [String: Any],
              let entries = payload["files"] as? [[String: Any]] else { throw CarnetVaultError.corrupted }

        var files: [String: Data] = [:]
        for entry in entries {
            guard let path = entry["path"] as? String, isAllowed(path), files[path] == nil,
                  let text = entry["data"] as? String, let data = Data(base64Encoded: text) else {
                throw CarnetVaultError.corrupted
            }
            files[path] = data
        }

        files = reassigningTakenIds(files, root: root)

        let manager = FileManager.default
        let id = "carnet-\(UUID().uuidString.prefix(8).lowercased())"
        let staging = root.appendingPathComponent(".restore-\(UUID().uuidString)", isDirectory: true)
        defer { try? manager.removeItem(at: staging) }
        let now = Int64((Date().timeIntervalSince1970 * 1000).rounded())
        let title = (carnet["title"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
        let meta: [String: Any] = [
            "id": id,
            "title": "\(title?.isEmpty == false ? title! : "Carnet") (\(suffix))",
            "coverColorArgb": carnet["coverColorArgb"] as? NSNumber ?? -2_503_238,
            "createdAtMs": carnet["createdAtMs"] as? NSNumber ?? NSNumber(value: now),
            "updatedAtMs": now,
        ]
        do {
            try manager.createDirectory(at: staging, withIntermediateDirectories: true)
            for (path, data) in files {
                let target = staging.appendingPathComponent(path)
                try manager.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                try data.write(to: target)
            }
            try JSONSerialization.data(withJSONObject: meta).write(to: staging.appendingPathComponent("meta.json"))
            try manager.moveItem(at: staging, to: root.appendingPathComponent(id, isDirectory: true))
        } catch {
            throw CarnetVaultError.io
        }
        return id
    }

    /// Les feuillets se retrouvent par leur seul identifiant : une copie qui garderait celui d'un feuillet présent
    /// pourrait être ouverte ou supprimée à sa place. Les liens de variantes suivent les nouveaux identifiants.
    private static func reassigningTakenIds(_ files: [String: Data], root: URL) -> [String: Data] {
        let manager = FileManager.default
        var taken: Set<String> = []
        for carnet in (try? manager.contentsOfDirectory(atPath: root.path)) ?? [] where !carnet.hasPrefix(".") {
            let path = root.appendingPathComponent(carnet).path
            // Casse ignorée : deux noms qui ne diffèrent que par elle désignent le même dossier sur certains volumes.
            for name in (try? manager.contentsOfDirectory(atPath: path)) ?? [] { taken.insert(name.lowercased()) }
        }
        var renamed: [String: String] = [:]
        for path in files.keys {
            let parts = path.split(separator: "/")
            guard parts.count > 1, taken.contains(parts[0].lowercased()) else { continue }
            let old = String(parts[0])
            if renamed[old] == nil { renamed[old] = "feuillet-\(UUID().uuidString.prefix(8).lowercased())" }
        }
        guard !renamed.isEmpty else { return files }

        var result: [String: Data] = [:]
        for (path, data) in files {
            var parts = path.split(separator: "/").map(String.init)
            var content = data
            if parts.count == 2, parts[1] == "meta.json" {
                content = rewritingIds(data, renamed: renamed, keys: ["id", "parentId"])
            } else if parts.count == 2, parts[1] == "variant-board.json" {
                content = rewritingIds(data, renamed: renamed, keys: ["id"])
            }
            if parts.count > 1, let new = renamed[parts[0]] { parts[0] = new }
            result[parts.joined(separator: "/")] = content
        }
        return result
    }

    /// Objet ou tableau d'objets JSON ; illisible, il est rendu tel quel.
    private static func rewritingIds(_ data: Data, renamed: [String: String], keys: [String]) -> Data {
        func rewrite(_ object: [String: Any]) -> [String: Any] {
            var object = object
            for key in keys {
                if let old = object[key] as? String, let new = renamed[old] { object[key] = new }
            }
            return object
        }
        let json = try? JSONSerialization.jsonObject(with: data)
        let updated: Any
        if let object = json as? [String: Any] {
            updated = rewrite(object)
        } else if let list = json as? [[String: Any]] {
            updated = list.map(rewrite)
        } else {
            return data
        }
        return (try? JSONSerialization.data(withJSONObject: updated, options: [.withoutEscapingSlashes])) ?? data
    }
}
