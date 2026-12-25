import AppKit

/// Striscia di icone sul bordo destro, sempre in vista (idea di Ivan, 24 dic 2026): ogni icona apre solo la sua
/// sezione del pannello, così non si scorre più per trovare QR, OBS o diretta. Ripremendola il pannello si chiude.
final class Fianco: NSView {
    static let larghezza: CGFloat = 62
    var scelta: (Int) -> Void = { _ in }
    private var voci: [Voce] = []

    init(_ v: [(nome: String, simbolo: String, aiuto: String)]) {
        super.init(frame: .zero)
        wantsLayer = true; layer?.backgroundColor = NSColor(white: 0.08, alpha: 1).cgColor
        layer?.masksToBounds = true
        // linea di separazione sul bordo sinistro, così la colonna si stacca dal pannello
        let bordo = NSView(); bordo.wantsLayer = true; bordo.layer?.backgroundColor = NSColor(white: 1, alpha: 0.10).cgColor
        bordo.translatesAutoresizingMaskIntoConstraints = false; addSubview(bordo)
        NSLayoutConstraint.activate([
            bordo.leadingAnchor.constraint(equalTo: leadingAnchor), bordo.topAnchor.constraint(equalTo: topAnchor),
            bordo.bottomAnchor.constraint(equalTo: bottomAnchor), bordo.widthAnchor.constraint(equalToConstant: 1),
        ])
        let pila = NSStackView(); pila.orientation = .vertical; pila.spacing = 4; pila.alignment = .centerX
        for (k, x) in v.enumerated() {
            let b = Voce(x.nome, x.simbolo, x.aiuto) { [weak self] in self?.scelta(k) }
            voci.append(b); pila.addArrangedSubview(b)
        }
        pila.translatesAutoresizingMaskIntoConstraints = false; addSubview(pila)
        NSLayoutConstraint.activate([pila.topAnchor.constraint(equalTo: topAnchor, constant: 10), pila.centerXAnchor.constraint(equalTo: centerXAnchor)])
    }
    required init?(coder: NSCoder) { fatalError() }

    /// k = sezione aperta, nil = pannello chiuso.
    func segna(_ k: Int?) { for (i, v) in voci.enumerated() { v.aperta = i == k } }
    /// Pallino colorato: la funzione è accesa anche se la sezione è chiusa (telefoni, diretta, registrazione).
    func acceso(_ k: Int, _ c: NSColor?) { if voci.indices.contains(k) { voci[k].luce = c } }

    private final class Voce: NSView {
        private let azione: () -> Void, immagine = NSImageView(), scritta: NSTextField, punto = NSView(), barra = NSView()
        private var sopra = false { didSet { colora() } }
        var aperta = false { didSet { if aperta != oldValue { colora() } } }
        var luce: NSColor? { didSet { if luce != oldValue { punto.isHidden = luce == nil; punto.layer?.backgroundColor = luce?.cgColor } } }

        init(_ nome: String, _ simbolo: String, _ aiuto: String, _ a: @escaping () -> Void) {
            azione = a; scritta = NSTextField(labelWithString: nome)
            super.init(frame: .zero)
            wantsLayer = true; layer?.cornerRadius = 8; toolTip = aiuto
            immagine.image = NSImage(systemSymbolName: simbolo, accessibilityDescription: nome)?.withSymbolConfiguration(.init(pointSize: 16, weight: .regular))
            scritta.font = .systemFont(ofSize: 10, weight: .medium)
            punto.wantsLayer = true; punto.layer?.cornerRadius = 3.5; punto.isHidden = true
            // barretta gialla a sinistra del riquadro, visibile solo quando la sezione è aperta
            barra.wantsLayer = true; barra.layer?.cornerRadius = 1.5; barra.layer?.backgroundColor = giallo.cgColor; barra.isHidden = true
            for v in [immagine, scritta, punto, barra] { v.translatesAutoresizingMaskIntoConstraints = false; addSubview(v) }
            NSLayoutConstraint.activate([
                widthAnchor.constraint(equalToConstant: 54), heightAnchor.constraint(equalToConstant: 46),
                immagine.centerXAnchor.constraint(equalTo: centerXAnchor), immagine.centerYAnchor.constraint(equalTo: topAnchor, constant: 17),
                scritta.centerXAnchor.constraint(equalTo: centerXAnchor), scritta.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -4),
                punto.widthAnchor.constraint(equalToConstant: 7), punto.heightAnchor.constraint(equalToConstant: 7),
                punto.topAnchor.constraint(equalTo: topAnchor, constant: 5), punto.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -9),
                barra.widthAnchor.constraint(equalToConstant: 3), barra.heightAnchor.constraint(equalToConstant: 26),
                barra.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 2), barra.centerYAnchor.constraint(equalTo: centerYAnchor),
            ])
            setAccessibilityElement(true); setAccessibilityRole(.button); setAccessibilityLabel(nome)
            colora()
        }
        required init?(coder: NSCoder) { fatalError() }
        private func colora() {
            let c = aperta ? giallo : NSColor(white: sopra ? 1.0 : 0.85, alpha: 1)
            immagine.contentTintColor = c; scritta.textColor = c
            // riquadro sempre visibile (6%), più chiaro al passaggio del mouse, giallo quando aperto
            layer?.backgroundColor = aperta ? giallo.withAlphaComponent(0.15).cgColor
                                            : NSColor(white: 1, alpha: sopra ? 0.10 : 0.06).cgColor
            barra.isHidden = !aperta
        }
        override func updateTrackingAreas() {
            super.updateTrackingAreas(); trackingAreas.forEach(removeTrackingArea)
            addTrackingArea(NSTrackingArea(rect: .zero, options: [.mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect], owner: self))
        }
        override func mouseEntered(with e: NSEvent) { sopra = true }
        override func mouseExited(with e: NSEvent) { sopra = false }
        override func hitTest(_ p: NSPoint) -> NSView? { super.hitTest(p) == nil ? nil : self }
        override func mouseDown(with e: NSEvent) {}
        override func acceptsFirstMouse(for e: NSEvent?) -> Bool { true }    // un clic basta anche se davanti c'è OBS
        override func mouseUp(with e: NSEvent) { if bounds.contains(convert(e.locationInWindow, from: nil)) { azione() } }
        override func accessibilityPerformPress() -> Bool { azione(); return true }
    }
}
