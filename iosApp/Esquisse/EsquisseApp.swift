import SwiftUI
import EsquisseShared

// Point d'entrée Compose : non activé tant que l'hôte Metal (engine/render_metal/host/main.mm) porte l'application.
struct EsquisseApp: App {
    var body: some Scene {
        WindowGroup {
            ComposeRootView()
                .ignoresSafeArea()
        }
    }
}

private struct ComposeRootView: UIViewControllerRepresentable {
    func makeUIViewController(context: Context) -> UIViewController {
        MainViewControllerKt.MainViewController {
            MetalCanvasView()
        }
    }

    func updateUIViewController(_ uiViewController: UIViewController, context: Context) {}
}
