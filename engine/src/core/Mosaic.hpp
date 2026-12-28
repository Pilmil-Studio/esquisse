// Mosaïque du motif raccordable, à l'affichage seulement : la feuille et ses copies voisines sur les axes raccordés
// (3 × 3 en X+Y, 3 × 1 ou 1 × 3 sinon). Mode 0 : la feuille seule. La feuille d'origine vient en premier.
#pragma once

#include <array>

namespace esquisse {

struct MosaicCopies {
    struct Offset {
        float x = 0.0f;  // pixels de toile
        float y = 0.0f;
    };
    std::array<Offset, 9> offsets{};
    int count = 1;
};

inline MosaicCopies mosaicCopies(int tileMode, int canvasW, int canvasH) noexcept {
    MosaicCopies m;
    const bool wrapX = tileMode == 1 || tileMode == 2;
    const bool wrapY = tileMode == 1 || tileMode == 3;
    for (int ky = wrapY ? -1 : 0; ky <= (wrapY ? 1 : 0); ++ky) {
        for (int kx = wrapX ? -1 : 0; kx <= (wrapX ? 1 : 0); ++kx) {
            if (kx != 0 || ky != 0) {
                m.offsets[static_cast<std::size_t>(m.count++)] = {static_cast<float>(kx * canvasW),
                                                                  static_cast<float>(ky * canvasH)};
            }
        }
    }
    return m;
}

// Vue toile → écran (3×3 en lignes) de la copie décalée de (dx, dy) pixels de toile.
template <typename T>
inline void mosaicView(const T view[9], float dx, float dy, T out[9]) noexcept {
    for (int i = 0; i < 9; ++i) {
        out[i] = view[i];
    }
    for (int row = 0; row < 3; ++row) {
        out[row * 3 + 2] += view[row * 3] * static_cast<T>(dx) + view[row * 3 + 1] * static_cast<T>(dy);
    }
}

}  // namespace esquisse
