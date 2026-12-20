import SwiftUI
import EsquisseShared

@main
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
