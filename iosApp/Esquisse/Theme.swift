import SwiftUI
import UIKit

/// Couleurs Pilmil : encre sur papier, inversées en apparence sombre. Accent réservé à l'état actif.
enum Ink {
    static let text = adaptive(light: 0x141413, dark: 0xF2F0EB)
    static let paper = adaptive(light: 0xF9F8F6, dark: 0x111110)
    static let border = adaptive(light: 0x141413, dark: 0xF2F0EB, alpha: 0.18)
    static let accent = adaptive(light: 0x2F4858, dark: 0x9DB8C9)

    static func adaptive(light: UInt32, dark: UInt32, alpha: CGFloat = 1) -> Color {
        Color(UIColor { traits in
            let rgb = traits.userInterfaceStyle == .dark ? dark : light
            return UIColor(
                red: CGFloat((rgb >> 16) & 0xFF) / 255,
                green: CGFloat((rgb >> 8) & 0xFF) / 255,
                blue: CGFloat(rgb & 0xFF) / 255,
                alpha: alpha
            )
        })
    }
}

/// Familles Pilmil, déclarées dans `UIAppFonts` (noms PostScript).
enum PilmilFont {
    static let serifName = "Fraunces-SemiBold"
    static let sansName = "IBMPlexSans"
    static let sansBoldName = "IBMPlexSans-SmBld"
    static let monoName = "IBMPlexMono"
    static let allNames = [serifName, sansName, sansBoldName, monoName]

    static let screenTitle = Font.custom(serifName, size: 28, relativeTo: .title)
    static let sectionTitle = Font.custom(serifName, size: 20, relativeTo: .title3)
    static let body = Font.custom(sansName, size: 17, relativeTo: .body)
    static let bodyBold = Font.custom(sansBoldName, size: 17, relativeTo: .body)
    static let note = Font.custom(sansName, size: 13, relativeTo: .footnote)
    static let value = Font.custom(monoName, size: 15, relativeTo: .body)
    static let count = Font.custom(monoName, size: 12, relativeTo: .caption)
    static let label = Font.custom(monoName, size: 11, relativeTo: .caption2)
}
