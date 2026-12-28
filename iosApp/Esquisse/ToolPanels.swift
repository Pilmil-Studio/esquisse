import SwiftUI
import UniformTypeIdentifiers

struct LayersPanel: View {
    @ObservedObject var tools: ToolModel

    var body: some View {
        ScrollView {
            VStack(spacing: 0) {
                ForEach(tools.nodes.reversed()) { node in
                    row(node)
                    Divider()
                }
            }
        }
        .frame(maxHeight: 220)
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                Button(L("layers.newGroup")) { tools.addGroup() }
                Button(L("layers.group")) { tools.groupSelected() }.disabled(tools.selectedNodes.isEmpty)
                Button(L("layers.up")) { tools.moveFocused(by: 1) }.disabled(tools.focusedNode == nil)
                Button(L("layers.down")) { tools.moveFocused(by: -1) }.disabled(tools.focusedNode == nil)
                if tools.focusedNode?.isGroup == true {
                    Button(L("layers.ungroup")) { tools.ungroupFocused() }
                    Button(L("action.delete")) { tools.removeFocusedGroup() }
                }
            }
            .buttonStyle(FlatButtonStyle())
            .padding(1)
        }
        if let node = tools.focusedNode {
            properties(node)
        }
    }

    private func row(_ node: LayerNode) -> some View {
        let selected = tools.selectedNodes.contains(node.id)
        let name = node.name.isEmpty ? "\(L(node.isGroup ? "layers.isGroup" : "tool.layers")) \(node.id)" : node.name
        return HStack(spacing: 8) {
            Button { tools.toggleSelected(node) } label: {
                Image(systemName: selected ? "checkmark.square" : "square").frame(width: 48, height: 48)
            }
            .accessibilityLabel("\(L("layers.select")) \(name)")
            Button { tools.focus(node) } label: {
                HStack {
                    if node.isGroup { Image(systemName: "folder") }
                    Text(name).font(node.id == tools.activeLayerId ? PilmilFont.bodyBold : PilmilFont.body)
                    Spacer()
                    if node.hasMask { Image(systemName: "circle.lefthalf.filled") }
                    if !node.visible { Image(systemName: "eye.slash") }
                }
                .frame(minHeight: 48)
                .contentShape(Rectangle())
            }
        }
        .buttonStyle(.plain)
        .padding(.leading, CGFloat(node.depth) * 24)
        .background(selected ? Ink.accent.opacity(0.1) : Color.clear)
    }

    @ViewBuilder private func properties(_ node: LayerNode) -> some View {
        ValueSlider(
            title: L("layers.opacity"),
            value: Binding(
                get: { node.opacity },
                set: { var next = node; next.opacity = $0; tools.updateNode(next) }
            ),
            range: 0...1,
            display: "\(Int((node.opacity * 100).rounded())) %"
        )
        HStack(spacing: 8) {
            Menu {
                ForEach(blendModes(for: node), id: \.self) { mode in
                    Button(L("blend.\(mode)")) { var next = node; next.blendMode = mode; tools.updateNode(next) }
                }
            } label: {
                Text("\(L("layers.blend")) : \(L("blend.\(node.blendMode)"))").frame(minHeight: 48)
            }
            Spacer()
            Button(L("layers.visible")) { var next = node; next.visible.toggle(); tools.updateNode(next) }
                .buttonStyle(FlatButtonStyle(active: node.visible))
            if !node.isGroup {
                Button(L("layers.clip")) { var next = node; next.clip.toggle(); tools.updateNode(next) }
                    .buttonStyle(FlatButtonStyle(active: node.clip))
                Button(L("layers.alphaLock")) { var next = node; next.alphaLock.toggle(); tools.updateNode(next) }
                    .buttonStyle(FlatButtonStyle(active: node.alphaLock))
            }
        }
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                if node.hasMask {
                    Button(L("mask.paint")) { tools.setPaintingMask(!tools.paintingMask) }
                        .buttonStyle(FlatButtonStyle(active: tools.paintingMask))
                    Button(L("mask.enabled")) { tools.setMaskEnabled(!node.maskEnabled) }
                        .buttonStyle(FlatButtonStyle(active: node.maskEnabled))
                    Button(L("mask.invert")) { tools.invertMask() }
                    if !node.isGroup {
                        Button(L("mask.apply")) { tools.removeMask(apply: true) }
                    }
                    Button(L("mask.remove")) { tools.removeMask(apply: false) }
                } else {
                    Button(L("mask.reveal")) { tools.addMask(0) }
                    Button(L("mask.hide")) { tools.addMask(1) }
                    Button(L("mask.fromSelection")) { tools.addMask(2) }.disabled(!tools.hasSelection)
                }
            }
            .buttonStyle(FlatButtonStyle())
            .padding(1)
        }
    }

    private func blendModes(for node: LayerNode) -> [Int32] {
        Array(0...16) + (node.isGroup ? [32] : [])
    }
}

struct TextPanel: View {
    @ObservedObject var tools: ToolModel
    private static let fonts = ["sans.ttf", "serif.ttf", "mono.ttf"]

    var body: some View {
        Text(L("text.hint")).font(PilmilFont.note)
        TextField(L("text.content"), text: $tools.text.draft.text, axis: .vertical)
            .lineLimit(1...3)
            .padding(8)
            .frame(minHeight: 48)
            .overlay(RoundedRectangle(cornerRadius: 4).stroke(Ink.border, lineWidth: 1))
        ChoiceRow(
            values: Self.fonts,
            selection: tools.text.draft.fontId,
            title: { L("text.font.\($0)") },
            pick: { tools.text.draft.fontId = $0 }
        )
        ChoiceRow(
            values: [0, 1, 2],
            selection: tools.text.draft.align,
            title: { L("text.align.\($0)") },
            pick: { tools.text.draft.align = $0 }
        )
        ValueSlider(
            title: L("text.size"),
            value: $tools.text.draft.fontPx,
            range: 16...400,
            display: "\(Int(tools.text.draft.fontPx)) px"
        )
        ValueSlider(
            title: L("text.angle"),
            value: $tools.text.draft.angleDeg,
            range: -180...180,
            display: "\(Int(tools.text.draft.angleDeg))°"
        )
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                Button(L(tools.text.draft.id == 0 ? "text.place" : "text.update")) { tools.saveText() }
                    .buttonStyle(FlatButtonStyle(active: true))
                    .disabled(tools.text.draft.text.isEmpty)
                Button(L("text.new")) { tools.newText() }.buttonStyle(FlatButtonStyle())
                ForEach(tools.text.layers) { layer in
                    Button(String(layer.text.prefix(16))) { tools.text.draft = layer }
                        .buttonStyle(FlatButtonStyle(active: tools.text.draft.id == layer.id))
                }
            }
            .padding(1)
        }
    }
}

struct VariantsPanel: View {
    @ObservedObject var tools: ToolModel
    let coordinator: EsquisseIosCoordinator
    @State private var name = ""
    @State private var step: Float = 0
    @State private var family: [IosFeuilletMeta] = []

    var body: some View {
        if tools.historyCount > 0 {
            ValueSlider(
                title: L("variants.step"),
                value: Binding(get: { step }, set: { step = $0.rounded() }),
                range: 0...Float(tools.historyCount),
                display: "\(Int(step))/\(tools.historyCount)"
            )
        }
        HStack(spacing: 8) {
            TextField(L("variants.name"), text: $name)
                .padding(8)
                .frame(minHeight: 48)
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(Ink.border, lineWidth: 1))
            Button(L("action.create")) {
                coordinator.createVariant(step: Int(step), name: name)
                name = ""
                family = coordinator.variantFamily()
            }
            .buttonStyle(FlatButtonStyle(active: true))
        }
        .onAppear {
            step = Float(tools.historyCount)
            family = coordinator.variantFamily()
        }
        if family.count > 1 {
            ScrollView {
                VStack(spacing: 0) {
                    ForEach(family, id: \.id) { sheet in
                        HStack {
                            Text(sheet.title)
                            Spacer()
                            if sheet.id == coordinator.activeFeuilletId {
                                SectionLabel(text: L("variants.current"))
                            } else {
                                Button(L("action.open")) {
                                    coordinator.openFeuillet(feuilletId: sheet.id)
                                    tools.select(nil)
                                }
                                .buttonStyle(FlatButtonStyle())
                            }
                        }
                        .frame(minHeight: 48)
                        Divider()
                    }
                }
            }
            .frame(maxHeight: 200)
        } else {
            Text(L("variants.empty"))
        }
    }
}

struct CarnetsView: View {
    let coordinator: EsquisseIosCoordinator
    @Environment(\.dismiss) private var dismiss
    @State private var carnets: [IosCarnetMeta] = []
    @State private var newName = ""
    @State private var renaming: IosCarnetMeta?
    @State private var deleting: IosCarnetMeta?
    @State private var renameText = ""
    @State private var saving: IosCarnetMeta?
    @State private var restoring: URL?
    @State private var picking = false
    @State private var passphrase = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack {
                Text(L("carnets.title")).font(PilmilFont.screenTitle)
                Spacer()
                Button(L("vault.restore")) { picking = true }.buttonStyle(FlatButtonStyle())
                Button(L("action.done")) { dismiss() }.buttonStyle(FlatButtonStyle())
            }
            .padding(16)
            Divider()
            ScrollView {
                VStack(spacing: 0) {
                    ForEach(carnets) { carnet in
                        row(carnet)
                        Divider()
                    }
                }
            }
            HStack(spacing: 8) {
                TextField(L("carnets.name"), text: $newName)
                    .padding(8)
                    .frame(minHeight: 48)
                    .overlay(RoundedRectangle(cornerRadius: 4).stroke(Ink.border, lineWidth: 1))
                Button(L("action.create")) {
                    coordinator.createCarnet(title: newName)
                    newName = ""
                    dismiss()
                }
                .buttonStyle(FlatButtonStyle(active: true))
                .disabled(newName.trimmingCharacters(in: .whitespaces).isEmpty)
            }
            .padding(16)
        }
        .font(PilmilFont.body)
        .foregroundStyle(Ink.text)
        .tint(Ink.accent)
        .background(Ink.paper)
        .onAppear { carnets = coordinator.listCarnets() }
        .fileImporter(isPresented: $picking, allowedContentTypes: [.data]) { result in
            if case .success(let url) = result {
                passphrase = ""
                restoring = url
            }
        }
        .alert(L("vault.restore"), isPresented: Binding(get: { restoring != nil }, set: { if !$0 { restoring = nil } })) {
            SecureField(L("vault.passphrase"), text: $passphrase)
            Button(L("action.open")) {
                if let url = restoring { coordinator.restoreVault(url: url, passphrase: passphrase) }
                passphrase = ""
                dismiss()
            }
            Button(L("action.cancel"), role: .cancel) { passphrase = "" }
        }
        .alert(L("vault.save"), isPresented: Binding(get: { saving != nil }, set: { if !$0 { saving = nil } })) {
            SecureField(L("vault.passphrase"), text: $passphrase)
            Button(L("action.save")) {
                let carnet = saving
                let secret = passphrase
                passphrase = ""
                dismiss()
                if let carnet {
                    // La feuille de partage s'ouvre depuis la galerie, une fois ce panneau fermé.
                    DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) {
                        coordinator.exportVault(carnet: carnet, passphrase: secret)
                    }
                }
            }
            .disabled(passphrase.count < CarnetVault.minPassphrase)
            Button(L("action.cancel"), role: .cancel) { passphrase = "" }
        } message: {
            Text(L("vault.hint"))
        }
        .alert(L("action.rename"), isPresented: Binding(get: { renaming != nil }, set: { if !$0 { renaming = nil } })) {
            TextField(L("carnets.name"), text: $renameText)
            Button(L("action.save")) {
                if let carnet = renaming { coordinator.renameCarnet(id: carnet.id, title: renameText) }
                carnets = coordinator.listCarnets()
            }
            Button(L("action.cancel"), role: .cancel) {}
        }
        .confirmationDialog(
            L("carnets.deleteConfirm"),
            isPresented: Binding(get: { deleting != nil }, set: { if !$0 { deleting = nil } }),
            titleVisibility: .visible
        ) {
            Button(L("action.delete"), role: .destructive) {
                if let carnet = deleting { coordinator.deleteCarnet(id: carnet.id) }
                carnets = coordinator.listCarnets()
            }
        }
    }

    private func row(_ carnet: IosCarnetMeta) -> some View {
        HStack(spacing: 8) {
            Button {
                coordinator.selectCarnet(id: carnet.id)
                dismiss()
            } label: {
                VStack(alignment: .leading) {
                    Text(carnet.title)
                        .font(carnet.id == coordinator.currentCarnetId ? PilmilFont.bodyBold : PilmilFont.body)
                    Text("\(carnet.sheetCount) \(L("carnets.sheets"))").font(PilmilFont.count)
                }
                .frame(maxWidth: .infinity, minHeight: 48, alignment: .leading)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            Button(L("vault.save")) {
                passphrase = ""
                saving = carnet
            }
            .buttonStyle(FlatButtonStyle())
            Button(L("action.rename")) {
                renameText = carnet.title
                renaming = carnet
            }
            .buttonStyle(FlatButtonStyle())
            if carnet.id != NotebookRepository.defaultCarnetId {
                Button(L("action.delete")) { deleting = carnet }.buttonStyle(FlatButtonStyle())
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 4)
    }
}

struct AnimationPanel: View {
    @ObservedObject var tools: ToolModel
    /// Non vide : lecture en cours, une entrée par pulsation.
    @State private var playback: [CGImage] = []
    @State private var tick = 0

    var body: some View {
        if !playback.isEmpty {
            Image(decorative: playback[tick % playback.count], scale: 1)
                .resizable()
                .scaledToFit()
                .frame(maxHeight: 260)
                .frame(maxWidth: .infinity)
                .overlay(Rectangle().stroke(Ink.border, lineWidth: 1))
                .task(id: tools.animation.fps) {
                    while !Task.isCancelled {
                        try? await Task.sleep(nanoseconds: 1_000_000_000 / UInt64(tools.animation.fps))
                        tick += 1
                    }
                }
        }
        ChoiceRow(
            values: tools.frames.map(\.id),
            selection: tools.currentFrame,
            title: { id in "\((tools.frames.firstIndex { $0.id == id } ?? 0) + 1)" },
            pick: { tools.selectFrame($0) },
            font: PilmilFont.value
        )
        ValueSlider(
            title: L("animation.hold"),
            value: Binding(
                get: { Float(tools.animation.hold(tools.currentFrame)) },
                set: { tools.setHold(Int($0.rounded())) }
            ),
            range: 1...24,
            display: "\(tools.animation.hold(tools.currentFrame))"
        )
        ValueSlider(
            title: L("animation.fps"),
            value: Binding(
                get: { Float(tools.animation.fps) },
                set: { value in tools.setAnimation { $0.fps = Int(value.rounded()) } }
            ),
            range: 4...24,
            display: "\(tools.animation.fps)"
        )
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                Button(L(playback.isEmpty ? "animation.play" : "animation.stop")) { togglePlayback() }
                    .buttonStyle(FlatButtonStyle(active: !playback.isEmpty))
                Button(L("action.add")) { stop(); tools.addFrame() }
                Button(L("animation.duplicate")) { stop(); tools.duplicateFrame() }
                Button(L("action.delete")) { stop(); tools.deleteFrame() }.disabled(tools.frames.count < 2)
                Button(L("animation.onionPrevious")) { tools.onionPrevious.toggle() }
                    .buttonStyle(FlatButtonStyle(active: tools.onionPrevious))
                Button(L("animation.onionNext")) { tools.onionNext.toggle() }
                    .buttonStyle(FlatButtonStyle(active: tools.onionNext))
                Button(L("animation.background")) {
                    stop()
                    tools.setSharedBackground(tools.animation.backgroundId < 0)
                }
                .buttonStyle(FlatButtonStyle(active: tools.animation.backgroundId >= 0))
                Button("GIF") { tools.exportGif() }
            }
            .buttonStyle(FlatButtonStyle())
            .padding(1)
        }
    }

    private func stop() {
        playback = []
        tick = 0
    }

    private func togglePlayback() {
        if playback.isEmpty {
            tick = 0
            playback = tools.frameImages().flatMap { Array(repeating: $0.image, count: $0.hold) }
        } else {
            stop()
        }
    }
}

struct VectorPanel: View {
    @ObservedObject var tools: ToolModel
    @State private var importing = false

    var body: some View {
        if tools.vectorLayer == nil {
            Text(L("vector.needLayer"))
        } else {
            ChoiceRow(
                values: [false, true],
                selection: tools.vectorMoving,
                title: { L($0 ? "vector.move" : "vector.draw") },
                pick: { tools.vectorMoving = $0 }
            )
            ValueSlider(
                title: L("vector.width"),
                value: $tools.vectorWidth,
                range: 1...96,
                display: "\(Int(tools.vectorWidth)) px"
            )
        }
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                Button(L("vector.newLayer")) { tools.addVectorLayer() }
                if tools.vectorLayer != nil {
                    Button(L("vector.closed")) { tools.vectorClosed.toggle() }
                        .buttonStyle(FlatButtonStyle(active: tools.vectorClosed))
                    Button(L("vector.filled")) { tools.vectorFilled.toggle() }
                        .buttonStyle(FlatButtonStyle(active: tools.vectorFilled))
                    Button(L("vector.restyle")) { tools.restyleSelectedPath() }.disabled(tools.selectedPath == nil)
                    Button(L("action.delete")) { tools.removeSelectedPath() }.disabled(tools.selectedPath == nil)
                    Button(L("vector.rasterize")) { tools.rasterizeVectorLayer() }
                }
                Button(L("vector.importSvg")) { importing = true }
                Button(L("vector.exportSvg")) { tools.exportSvg() }
            }
            .buttonStyle(FlatButtonStyle())
            .padding(1)
        }
        .fileImporter(isPresented: $importing, allowedContentTypes: [.svg]) { result in
            if case .success(let url) = result { tools.importSvg(url) }
        }
    }
}
