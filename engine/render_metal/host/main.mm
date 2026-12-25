// Ancien point d'entrée autonome conservé sans main() ni classe UIView :
// iosApp/Esquisse/EsquisseApp.swift porte désormais l'unique @main SwiftUI + Compose Multiplatform
// et MetalCanvasView.swift porte la vue Metal. PencilInput.hpp reste intact pour PencilInputTests.mm.
#include "PencilInput.hpp"

namespace esquisse::host {

void retired_host_anchor() noexcept {
    (void)sizeof(es_raw_sample);
}

} // namespace esquisse::host
