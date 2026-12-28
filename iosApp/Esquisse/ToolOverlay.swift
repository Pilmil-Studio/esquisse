import SwiftUI

enum Ink {
    static let text = Color(red: 0.078, green: 0.078, blue: 0.075)
    static let paper = Color(red: 0.976, green: 0.973, blue: 0.965)
    static let border = Color(red: 0.078, green: 0.078, blue: 0.075).opacity(0.18)
    static let accent = Color(red: 0.184, green: 0.282, blue: 0.345)
}

struct FlatButtonStyle: ButtonStyle {
    var active = false
    @Environment(\.isEnabled) private var isEnabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.body)
            .lineLimit(1)
            .padding(.horizontal, 12)
            .frame(minWidth: 48, minHeight: 48)
            .foregroundStyle(active ? Ink.paper : Ink.text)
            .background(active ? Ink.accent : Ink.paper)
            .clipShape(RoundedRectangle(cornerRadius: 4))
            .overlay(RoundedRectangle(cornerRadius: 4).stroke(Ink.border, lineWidth: 1))
            .opacity(isEnabled ? (configuration.isPressed ? 0.6 : 1) : 0.35)
    }
}

struct SectionLabel: View {
    let text: String
    var body: some View {
        Text(text.uppercased())
            .font(.system(size: 11, design: .monospaced))
            .tracking(0.9)
    }
}

/// Curseur avec libellé et valeur chiffrée.
struct ValueSlider: View {
    let title: String
    let value: Binding<Float>
    let range: ClosedRange<Float>
    let display: String

    var body: some View {
        HStack(spacing: 12) {
            Text(title).frame(width: 110, alignment: .leading)
            Slider(value: value, in: range).frame(minHeight: 48)
            Text(display).font(.system(.body, design: .monospaced)).frame(width: 64, alignment: .trailing)
        }
    }
}

/// Barre d'outils et panneaux posés sur la toile ; accès aux carnets depuis la galerie.
struct ToolOverlay: View {
    @ObservedObject var tools: ToolModel
    let coordinator: EsquisseIosCoordinator
    @State private var showCarnets = false

    var body: some View {
        VStack(spacing: 8) {
            Spacer(minLength: 0)
            if tools.canvasVisible {
                if let tool = tools.tool {
                    ToolPanel(tool: tool, tools: tools, coordinator: coordinator)
                }
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 8) {
                        ForEach(CanvasTool.allCases) { tool in
                            Button(tool.title) { tools.select(tool) }
                                .buttonStyle(FlatButtonStyle(active: tools.tool == tool))
                        }
                    }
                    .padding(8)
                }
                .fixedSize(horizontal: false, vertical: true)
                .background(Ink.paper)
                .overlay(Rectangle().stroke(Ink.border, lineWidth: 1))
            } else {
                HStack {
                    Button("\(L("carnets.title")) · \(coordinator.currentCarnetTitle)") { showCarnets = true }
                        .buttonStyle(FlatButtonStyle())
                    Spacer()
                }
            }
        }
        .padding(12)
        .foregroundStyle(Ink.text)
        .tint(Ink.accent)
        .environment(\.colorScheme, .light)
        .sheet(isPresented: $showCarnets) {
            CarnetsView(coordinator: coordinator)
                .environment(\.colorScheme, .light)
        }
    }
}

private struct ToolPanel: View {
    let tool: CanvasTool
    @ObservedObject var tools: ToolModel
    let coordinator: EsquisseIosCoordinator

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Text(tool.title).font(.system(.title3, design: .serif))
                Spacer()
                Button(L("action.done")) { tools.select(nil) }.buttonStyle(FlatButtonStyle())
            }
            Divider()
            content
        }
        .padding(12)
        .frame(maxWidth: 640)
        .background(Ink.paper)
        .overlay(Rectangle().stroke(Ink.border, lineWidth: 1))
    }

    @ViewBuilder private var content: some View {
        switch tool {
        case .pipette: Text(L("pipette.hint"))
        case .fill: FillPanel(tools: tools)
        case .selection: SelectionPanel(tools: tools)
        case .symmetry: SymmetryPanel(tools: tools)
        case .brush: BrushPanel(tools: tools)
        case .layers: LayersPanel(tools: tools)
        case .text: TextPanel(tools: tools)
        case .vector: VectorPanel(tools: tools)
        case .animation: AnimationPanel(tools: tools)
        case .variants: VariantsPanel(tools: tools, coordinator: coordinator)
        case .document: DocumentPanel(tools: tools)
        }
    }
}

/// Rangée de choix exclusifs, défilante si elle dépasse le panneau.
struct ChoiceRow<Value: Hashable>: View {
    let values: [Value]
    let selection: Value
    let title: (Value) -> String
    let pick: (Value) -> Void

    var body: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                ForEach(values, id: \.self) { value in
                    Button(title(value)) { pick(value) }
                        .buttonStyle(FlatButtonStyle(active: value == selection))
                }
            }
            .padding(1)
        }
    }
}

private struct FillOptionControls: View {
    @ObservedObject var tools: ToolModel

    var body: some View {
        ValueSlider(
            title: L("fill.tolerance"),
            value: $tools.fillOptions.tolerance,
            range: 0...1,
            display: "\(Int((tools.fillOptions.tolerance * 100).rounded())) %"
        )
        ValueSlider(
            title: L("fill.gap"),
            value: Binding(
                get: { Float(tools.fillOptions.gapPx) },
                set: { tools.fillOptions.gapPx = Int($0.rounded()) }
            ),
            range: 0...8,
            display: "\(tools.fillOptions.gapPx) px"
        )
        Toggle(L("fill.all"), isOn: $tools.fillOptions.referenceAll).frame(minHeight: 48)
    }
}

private struct FillPanel: View {
    @ObservedObject var tools: ToolModel
    var body: some View { FillOptionControls(tools: tools) }
}

private struct SelectionPanel: View {
    @ObservedObject var tools: ToolModel

    var body: some View {
        if let transform = tools.transform {
            ValueSlider(
                title: L("transform.scale"),
                value: Binding(
                    get: { transform.scale },
                    set: { value in tools.updateTransform { $0.scale = value } }
                ),
                range: 0.1...4,
                display: "\(Int((transform.scale * 100).rounded())) %"
            )
            ValueSlider(
                title: L("transform.angle"),
                value: Binding(
                    get: { transform.angleDeg },
                    set: { value in tools.updateTransform { $0.angleDeg = value.rounded() } }
                ),
                range: -180...180,
                display: "\(Int(transform.angleDeg))°"
            )
            HStack(spacing: 8) {
                Button(L("transform.flip")) { tools.updateTransform { $0.flipped.toggle() } }
                    .buttonStyle(FlatButtonStyle(active: transform.flipped))
                Spacer()
                Button(L("action.cancel")) { tools.cancelTransform() }.buttonStyle(FlatButtonStyle())
                Button(L("action.apply")) { tools.commitTransform() }.buttonStyle(FlatButtonStyle(active: true))
            }
        } else {
            ChoiceRow(
                values: SelectionShape.allCases,
                selection: tools.selectionShape,
                title: { L("selection.\($0.rawValue)") },
                pick: { tools.selectionShape = $0 }
            )
            ChoiceRow(
                values: SelectionMode.allCases,
                selection: tools.selectionMode,
                title: { L("selection.\($0)") },
                pick: { tools.selectionMode = $0 }
            )
            if tools.selectionShape == .wand {
                FillOptionControls(tools: tools)
            }
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 8) {
                    Button(L("selection.all")) { tools.selectAll() }
                    Button(L("selection.invert")) { tools.invertSelection() }
                    Button(L("selection.clear")) { tools.clearSelection() }.disabled(!tools.hasSelection)
                    Button(L("selection.erase")) { tools.eraseSelection() }.disabled(!tools.hasSelection)
                    Button(L("selection.copy")) { tools.copySelection(cut: false) }.disabled(!tools.hasSelection)
                    Button(L("selection.cut")) { tools.copySelection(cut: true) }.disabled(!tools.hasSelection)
                    Button(L("selection.transform")) { tools.beginTransform() }
                }
                .buttonStyle(FlatButtonStyle())
                .padding(1)
            }
        }
    }
}

private struct SymmetryPanel: View {
    @ObservedObject var tools: ToolModel

    var body: some View {
        ChoiceRow(
            values: SymmetryMode.allCases,
            selection: tools.symmetry.mode,
            title: { L("symmetry.\($0)") },
            pick: { tools.symmetry.mode = $0 }
        )
        if tools.symmetry.mode == .radial {
            ValueSlider(
                title: L("symmetry.count"),
                value: Binding(
                    get: { Float(tools.symmetry.radialCount) },
                    set: { tools.symmetry.radialCount = Int($0.rounded()) }
                ),
                range: 2...16,
                display: "\(tools.symmetry.radialCount)"
            )
        }
    }
}

private struct BrushPanel: View {
    @ObservedObject var tools: ToolModel

    private var tuning: BrushTuning { tools.tunings[tools.brushId] ?? BrushTuning() }

    private func slider(
        _ key: String,
        _ field: WritableKeyPath<BrushTuning, Float?>,
        range: ClosedRange<Float>,
        preset: Float
    ) -> some View {
        let current = tuning[keyPath: field]
        return ValueSlider(
            title: L(key),
            value: Binding(
                get: { current ?? preset },
                set: { value in
                    var next = tuning
                    next[keyPath: field] = value
                    tools.setTuning(next)
                }
            ),
            range: range,
            display: current.map { "\(Int(($0 * 100).rounded())) %" } ?? "-"
        )
    }

    var body: some View {
        // 17 (tampon de clonage) demande une source : absent de cette liste.
        ChoiceRow(
            values: Array(Int32(0)...Int32(16)),
            selection: tools.brushId,
            title: { L("brush.\($0)") },
            pick: { tools.pickBrush($0) }
        )
        slider("brush.hardness", \.hardness, range: 0...1, preset: 0.5)
        slider("brush.grain", \.grain, range: 0...1, preset: 0.5)
        slider("brush.spacing", \.spacing, range: 0.02...1, preset: 0.15)
        slider("brush.scatter", \.scatter, range: 0...2, preset: 0)
        Button(L("action.reset")) { tools.setTuning(BrushTuning()) }
            .buttonStyle(FlatButtonStyle())
            .disabled(tuning.isDefault)
    }
}

private struct DocumentPanel: View {
    @ObservedObject var tools: ToolModel

    private static let papers: [UInt32] = [0xFFFF_FFFF, 0xFFF7_F4EE, 0xFFE8_E6E1, 0xFF8A_877F, 0xFF14_1413]

    var body: some View {
        SectionLabel(text: L("document.paper"))
        HStack(spacing: 8) {
            ForEach(Self.papers, id: \.self) { argb in
                Button {
                    var paper = tools.paper
                    paper.colorArgb = argb
                    tools.setPaper(paper)
                } label: {
                    RoundedRectangle(cornerRadius: 4)
                        .fill(Color(argb: argb))
                        .frame(width: 48, height: 48)
                        .overlay(
                            RoundedRectangle(cornerRadius: 4)
                                .stroke(
                                    tools.paper.colorArgb == argb ? Ink.accent : Ink.border,
                                    lineWidth: tools.paper.colorArgb == argb ? 3 : 1
                                )
                        )
                }
                .accessibilityLabel("\(L("document.paper")) \(String(format: "#%06X", argb & 0xFF_FFFF))")
            }
        }
        ValueSlider(
            title: L("document.grain"),
            value: Binding(
                get: { tools.paper.grain },
                set: { var paper = tools.paper; paper.grain = $0; tools.setPaper(paper) }
            ),
            range: 0...1,
            display: "\(Int((tools.paper.grain * 100).rounded())) %"
        )
        SectionLabel(text: L("document.grid"))
        ChoiceRow(
            values: Array(0...4),
            selection: tools.paper.gridType,
            title: { L("grid.\($0)") },
            pick: { var paper = tools.paper; paper.gridType = $0; tools.setPaper(paper) }
        )
        Toggle(
            L("document.grayscale"),
            isOn: Binding(
                get: { tools.paper.grayscale },
                set: { var paper = tools.paper; paper.grayscale = $0; tools.setPaper(paper) }
            )
        )
        .frame(minHeight: 48)
    }
}

extension Color {
    init(argb: UInt32) {
        self.init(
            red: Double((argb >> 16) & 0xFF) / 255,
            green: Double((argb >> 8) & 0xFF) / 255,
            blue: Double(argb & 0xFF) / 255
        )
    }
}
