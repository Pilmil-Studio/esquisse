import Foundation

/// Utilitaires de plateforme iOS / iPadOS pour le stockage local hors ligne.
enum PlatformIos {
    static func defaultDocumentDirectory() -> String {
        let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first!
        let dir = docs.appendingPathComponent("feuillet-actif", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir.path
    }
}
