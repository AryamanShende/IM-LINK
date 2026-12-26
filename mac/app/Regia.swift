// Vista "Regia" (dal 16 dic 2026, bozza in bozze-ui/regia.html): Raw e Output affiancati, striscia del replay
// (clic = slow-mo da quel punto), quattro tasti grandi, livello audio e riga di stato. Si alterna con l'OSD (tasto W)
// o si spegne dal pannello (Output › Window). Solo nella finestra: non va in uscita, OBS, registrazioni o diretta.
import AppKit
import AVFoundation
import CoreImage

/// Un monitor della regia: titolo sopra, video adattato al riquadro.
final class MonitorRegia: NSView {
    let schermo = Schermo()
    let titolo = NSTextField(labelWithString: ""), nota = NSTextField(labelWithString: "")
    let riquadro = NSView()
    let alto = NSTextField(labelWithString: ""), basso = NSTextField(labelWithString: "")
    let tally = NSTextField(labelWithString: "")

    init(_ t: String, _ n: String) {
        super.init(frame: .zero)
        titolo.stringValue = t; nota.stringValue = n
        titolo.font = .monospacedSystemFont(ofSize: 11, weight: .bold); titolo.textColor = NSColor(white: 0.85, alpha: 1)
        nota.font = .monospacedSystemFont(ofSize: 11, weight: .regular); nota.textColor = NSColor(white: 0.5, alpha: 1)
        nota.alignment = .right
        riquadro.wantsLayer = true
        riquadro.layer?.backgroundColor = NSColor.black.cgColor
        riquadro.layer?.cornerRadius = 6; riquadro.layer?.masksToBounds = true
        riquadro.layer?.borderWidth = 2; riquadro.layer?.borderColor = NSColor(white: 0.2, alpha: 1).cgColor
        riquadro.layer?.addSublayer(schermo.strato)
        for l in [alto, basso] { l.maximumNumberOfLines = 3 }
        tally.font = .monospacedSystemFont(ofSize: 11, weight: .bold)
        tally.wantsLayer = true; tally.drawsBackground = true; tally.layer?.cornerRadius = 3; tally.layer?.masksToBounds = true
        tally.isHidden = true
        for v in [titolo, nota, riquadro] { v.translatesAutoresizingMaskIntoConstraints = false; addSubview(v) }
        for v in [alto, basso, tally] { v.translatesAutoresizingMaskIntoConstraints = false; riquadro.addSubview(v) }
        NSLayoutConstraint.activate([
            titolo.topAnchor.constraint(equalTo: topAnchor), titolo.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 2),
            nota.firstBaselineAnchor.constraint(equalTo: titolo.firstBaselineAnchor), nota.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -2),
            nota.leadingAnchor.constraint(greaterThanOrEqualTo: titolo.trailingAnchor, constant: 10),
            riquadro.topAnchor.constraint(equalTo: titolo.bottomAnchor, constant: 5),
            riquadro.leadingAnchor.constraint(equalTo: leadingAnchor), riquadro.trailingAnchor.constraint(equalTo: trailingAnchor),
            riquadro.bottomAnchor.constraint(equalTo: bottomAnchor),
            alto.topAnchor.constraint(equalTo: riquadro.topAnchor, constant: 8), alto.leadingAnchor.constraint(equalTo: riquadro.leadingAnchor, constant: 10),
            basso.bottomAnchor.constraint(equalTo: riquadro.bottomAnchor, constant: -8), basso.leadingAnchor.constraint(equalTo: riquadro.leadingAnchor, constant: 10),
            tally.topAnchor.constraint(equalTo: riquadro.topAnchor, constant: 8), tally.leadingAnchor.constraint(equalTo: riquadro.leadingAnchor, constant: 10),
        ])
    }
    required init?(coder: NSCoder) { fatalError() }

    override func layout() {
        super.layout()
        CATransaction.begin(); CATransaction.setDisableActions(true)
        schermo.strato.frame = riquadro.bounds
        CATransaction.commit()
    }

    /// Etichetta sul video in alto a sinistra: PROGRAM, ON AIR, SLOW-MO…
    func segna(_ t: String?, _ sfondo: NSColor, _ testo: NSColor, bordo: NSColor?) {
        tally.isHidden = t == nil
        tally.stringValue = " " + (t ?? "") + " "
        tally.backgroundColor = sfondo; tally.textColor = testo
        riquadro.layer?.borderColor = (bordo ?? NSColor(white: 0.2, alpha: 1)).cgColor
    }
}

/// Miniature dell'uscita, quattro al secondo (~18 MB per un minuto), per la striscia del replay (thread dell'uscita → coda propria).
final class Miniature {
    private let coda = DispatchQueue(label: "miniature", qos: .utility)
    private let ci = CIContext(options: [.cacheIntermediates: false])
    private let lucchetto = NSLock()
    private var _elenco: [(t: Double, img: CGImage)] = []
    private var ultima = -10.0
    private static let srgb = CGColorSpace(name: CGColorSpace.sRGB)!
    var elenco: [(t: Double, img: CGImage)] { lucchetto.lock(); defer { lucchetto.unlock() }; return _elenco }

    func aggiungi(_ pb: CVPixelBuffer, _ t: Double) {
        guard t - ultima >= 0.25 else { return }    // 4 al secondo: bastano anche con lo zoom a 10 s
        ultima = t
        // L'immagine si crea qui, sul thread dell'uscita, con lo spazio colore dato: CIImage non legge gli
        // "attachment" del buffer mentre un altro thread li cambia (crash 19 dic 2026 a 1080p 100/120 fps).
        let im = CIImage(cvPixelBuffer: pb, options: [.colorSpace: Miniature.srgb])
        coda.async { [self] in
            let k = 160 / max(im.extent.width, 1)
            let s = im.transformed(by: CGAffineTransform(scaleX: k, y: k))
            guard let cg = ci.createCGImage(s, from: s.extent) else { return }
            lucchetto.lock()
            _elenco.append((t, cg))
            _elenco.removeAll { t - $0.t > Replay.secondi + 2 }
            lucchetto.unlock()
        }
    }
    func svuota() { lucchetto.lock(); _elenco.removeAll(); lucchetto.unlock(); ultima = -10 }
}

/// Striscia del replay (fino a 1 minuto) con le miniature dell'uscita, come una timeline.
/// - Riquadro giallo = pezzo che va in slow-mo: clic o trascinamento = slow-mo da lì; il bordo sinistro si tira
///   per cambiare la durata (2–30 s).
/// - Segnalini bianchi: tasto B durante il dal vivo; si trascinano per correggerli, clic = slow-mo centrato,
///   clic destro = via. Puntini gialli: trick trovati dal vivo (privato), clic = slow-mo centrato.
/// - Zoom: rotellina o due dita sopra la barra, o i tasti 10/20/30/60 s accanto al titolo.
/// - Rallentamento: 2× a 50/60 fps; a 100 fps tasti 2× / 4× dopo lo zoom.
/// - 10/20/30/60 s: zoom della barra e durata del replay salvato con S.
/// - SAVE CLIP (Shift+S): salva solo il pezzo del riquadro giallo, a velocità normale.
final class StrisciaReplay: NSView {
    var durata = 0.0 { didSet { if durata != oldValue { needsDisplay = true } } }
    var attivo = false { didSet { if attivo != oldValue { needsDisplay = true } } }
    /// true se l'esecuzione in corso è un REPLAY a velocità normale (non slow-mo): cambia solo l'etichetta.
    var modoNormale = false
    var scelto = 10.0 { didSet { if scelto != oldValue { needsDisplay = true; window?.invalidateCursorRects(for: self) } } }  // secondi fa in cui inizia il pezzo giallo
    var lungo = Rallenty.secondi { didSet { if lungo != oldValue { needsDisplay = true } } }
    var miniature: [(t: Double, img: CGImage)] = [] { didSet { needsDisplay = true } }
    var trick: [Double] = [] { didSet { if trick != oldValue { needsDisplay = true } } }   // istanti (adesso())
    private(set) var segni: [Double] = []                                                   // istanti (adesso())
    var azione: (Double) -> Void = { _ in }
    /// Vero quando l'utente ha scelto a mano il punto sulla striscia: il riquadro resta lì (non torna
    /// a "adesso") e lo slow-mo parte solo col tasto SLOW-MO/M, non da solo al rilascio.
    var sceltaManuale = false
    /// Rallentamento: a 50/60 fps solo 2×; a 100 fps due tasti 2× / 4× dopo lo zoom.
    var fattori: [Double] = [2] { didSet { if fattori != oldValue { needsDisplay = true; window?.invalidateCursorRects(for: self) } } }
    var fattore = 2.0 { didSet { if fattore != oldValue { needsDisplay = true } } }
    var sceltaFattore: (Double) -> Void = { _ in }
    /// Tasto "SAVE CLIP" (o Shift+S): salva solo il pezzo nel riquadro giallo, a velocità normale.
    var salvaClip: () -> Void = {}
    /// Quanti secondi mostra la barra (zoom).
    /// È anche la durata del replay salvato con S (10/20/30/60 s), ricordata tra un avvio e l'altro.
    private(set) var vista = StrisciaReplay.vistaSalvata { didSet { needsDisplay = true; window?.invalidateCursorRects(for: self); UserDefaults.standard.set(vista, forKey: "replayDurata") } }
    static var vistaSalvata: Double { let v = UserDefaults.standard.double(forKey: "replayDurata"); return zoom.contains(v) ? v : Replay.secondi }
    static let zoom: [Double] = [10, 20, 30, 60]
    /// Vero mentre si trascina: la regia non riporta il riquadro alla fine.
    private(set) var inMano = false
    private enum Presa { case sposta, bordo, segno(Int, CGFloat) }
    private var presa: Presa?
    private let memoria = Replay.secondi

    /// Tasto B: segnalino adesso.
    func segna() { segni.append(adesso()); needsDisplay = true }
    private func pulisci() { let ora = adesso(); segni.removeAll { ora - $0 > memoria } }

    override var isFlipped: Bool { true }
    private var barra: NSRect { let b = bounds.insetBy(dx: 1, dy: 1); return NSRect(x: b.minX + 10, y: 34, width: b.width - 20, height: 40) }
    private func x(_ fa: Double) -> CGFloat { barra.minX + CGFloat((vista - fa) / vista) * barra.width }
    private func fa(_ x: CGFloat) -> Double { (1 - Double((x - barra.minX) / barra.width)) * vista }
    private var visibile: Double { min(durata, vista) }

    private let attTitolo: [NSAttributedString.Key: Any] = [.font: NSFont.monospacedSystemFont(ofSize: 11, weight: .bold), .foregroundColor: NSColor(white: 0.85, alpha: 1)]
    private let attPiccolo: [NSAttributedString.Key: Any] = [.font: NSFont.monospacedSystemFont(ofSize: 10.5, weight: .semibold), .foregroundColor: NSColor(white: 0.6, alpha: 1)]
    private var titolo: String { String(format: "REPLAY · LAST %.0f s", min(vista, memoria)) }   // = quanto salva S
    /// Rettangoli dei tasti dello zoom, dopo il titolo.
    private var tastiZoom: [(Double, NSRect)] {
        var x0 = bounds.minX + 11 + NSAttributedString(string: titolo, attributes: attTitolo).size().width + 18
        return Self.zoom.map { z in
            let s = NSAttributedString(string: String(format: "%.0f s", z), attributes: attPiccolo).size()
            defer { x0 += s.width + 14 }
            return (z, NSRect(x: x0, y: 5, width: s.width + 10, height: 17))
        }
    }

    /// Tasti 2× / 4× (solo se la sorgente li permette), dopo quelli dello zoom.
    private var tastiFattore: [(Double, NSRect)] {
        guard fattori.count > 1, var x0 = tastiZoom.last.map({ $0.1.maxX + 16 }) else { return [] }
        return fattori.map { f in
            let s = NSAttributedString(string: String(format: "%.0f×", f), attributes: attPiccolo).size()
            defer { x0 += s.width + 14 }
            return (f, NSRect(x: x0, y: 5, width: s.width + 10, height: 17))
        }
    }

    /// Tasto "SAVE CLIP" dopo zoom e 2×/4×.
    private var tastoClip: NSRect {
        let x0 = ((tastiFattore.last ?? tastiZoom.last).map { $0.1.maxX } ?? 0) + 16
        let s = NSAttributedString(string: "SAVE CLIP ⇧S", attributes: attPiccolo).size()
        return NSRect(x: x0, y: 5, width: s.width + 12, height: 17)
    }

    override func draw(_ r: NSRect) {
        pulisci()
        let b = bounds.insetBy(dx: 1, dy: 1), barra = self.barra, ora = adesso()
        NSColor(white: 0.11, alpha: 1).setFill()
        NSBezierPath(roundedRect: b, xRadius: 8, yRadius: 8).fill()
        NSAttributedString(string: titolo, attributes: attTitolo).draw(at: NSPoint(x: b.minX + 10, y: 7))
        // zoom
        for (z, q) in tastiZoom {
            let su = abs(z - vista) < 0.5
            (su ? giallo : NSColor(white: 0.2, alpha: 1)).setFill()
            NSBezierPath(roundedRect: q, xRadius: 4, yRadius: 4).fill()
            var a = attPiccolo; a[.foregroundColor] = su ? NSColor.black : NSColor(white: 0.7, alpha: 1)
            NSAttributedString(string: String(format: "%.0f s", z), attributes: a).draw(at: NSPoint(x: q.minX + 5, y: q.minY + 1.5))
        }
        for (f, q) in tastiFattore {
            let su = abs(f - fattore) < 0.5
            (su ? giallo : NSColor(white: 0.2, alpha: 1)).setFill()
            NSBezierPath(roundedRect: q, xRadius: 4, yRadius: 4).fill()
            var a = attPiccolo; a[.foregroundColor] = su ? NSColor.black : NSColor(white: 0.7, alpha: 1)
            NSAttributedString(string: String(format: "%.0f×", f), attributes: a).draw(at: NSPoint(x: q.minX + 5, y: q.minY + 1.5))
        }
        do {
            let q = tastoClip, p = NSBezierPath(roundedRect: q.insetBy(dx: 0.5, dy: 0.5), xRadius: 4, yRadius: 4)
            giallo.withAlphaComponent(durata >= 2 ? 1 : 0.35).setStroke(); p.lineWidth = 1; p.stroke()
            var a = attPiccolo; a[.foregroundColor] = giallo.withAlphaComponent(durata >= 2 ? 1 : 0.35)
            NSAttributedString(string: "SAVE CLIP ⇧S", attributes: a).draw(at: NSPoint(x: q.minX + 6, y: q.minY + 1.5))
        }
        let fineZoom = tastoClip.maxX
        let attN: [NSAttributedString.Key: Any] = [.font: NSFont.monospacedSystemFont(ofSize: 11, weight: .regular), .foregroundColor: attivo ? giallo : NSColor(white: 0.5, alpha: 1)]
        let note = attivo ? [modoNormale ? "on air: replay" : "on air: slow-mo replay"] : durata < 2 ? ["filling…"]
            : [String(format: "slow-mo %.0f s %.0f× · B marks · drag the left edge: length", lungo, fattore),
               String(format: "slow-mo %.0f s %.0f× · B marks", lungo, fattore), String(format: "slow-mo %.0f s %.0f×", lungo, fattore),
               String(format: "%.0f s %.0f×", lungo, fattore)]
        if let sN = note.map({ NSAttributedString(string: $0, attributes: attN) }).first(where: { $0.size().width < b.maxX - 20 - fineZoom }) {
            sN.draw(at: NSPoint(x: b.maxX - 10 - sN.size().width, y: 7))
        }
        // fondo: vuoto dove la memoria non arriva ancora
        NSColor(white: 0.14, alpha: 1).setFill()
        NSBezierPath(roundedRect: barra, xRadius: 3, yRadius: 3).fill()
        // miniature: la barra è divisa in caselle larghe quanto una miniatura 4:3; in ognuna quella più vicina
        if let g = NSGraphicsContext.current?.cgContext, visibile > 0, !miniature.isEmpty {
            let h = barra.height, wi = h * 4 / 3
            let n = max(1, Int(barra.width / wi)), w = barra.width / CGFloat(n)
            g.saveGState()
            NSBezierPath(roundedRect: barra, xRadius: 3, yRadius: 3).addClip()
            var j = 0
            for k in 0..<n {
                let x0 = barra.minX + CGFloat(k) * w
                let centro = fa(x0 + w / 2)
                guard centro <= visibile else { continue }
                let tc = ora - centro
                while j + 1 < miniature.count && abs(miniature[j + 1].t - tc) <= abs(miniature[j].t - tc) { j += 1 }
                let m = miniature[j]
                guard abs(m.t - tc) < max(1, vista / Double(n)) else { continue }
                let iw = h * CGFloat(m.img.width) / CGFloat(max(m.img.height, 1))
                let dest = NSRect(x: x0 + (w - iw) / 2, y: barra.minY, width: iw, height: h)
                g.saveGState()
                g.clip(to: NSRect(x: x0 + 1, y: barra.minY, width: max(w - 2, 1), height: h))
                g.translateBy(x: 0, y: dest.maxY + dest.minY); g.scaleBy(x: 1, y: -1)   // vista capovolta
                g.draw(m.img, in: dest)
                g.restoreGState()
            }
            g.restoreGState()
        }
        // tacche sotto: una al secondo fino a 30 s, ogni 5 s a 60 s
        let passo = vista > 30 ? 5.0 : 1.0
        NSColor(white: 0.35, alpha: 1).setFill()
        var f = 0.0
        while f <= vista { let xx = x(f); NSRect(x: xx - 0.5, y: barra.maxY + 1, width: 1, height: f.truncatingRemainder(dividingBy: 10) == 0 ? 5 : 3).fill(); f += passo }
        // pezzo dello slow-mo (anche se in parte fuori dallo zoom)
        NSGraphicsContext.saveGraphicsState()
        NSBezierPath(rect: NSRect(x: barra.minX - 4, y: 0, width: barra.width + 8, height: bounds.height)).addClip()
        let sel = NSRect(x: x(scelto), y: barra.minY - 3, width: CGFloat(lungo / vista) * barra.width, height: barra.height + 6)
        giallo.withAlphaComponent(attivo ? 0.3 : 0.15).setFill()
        let p = NSBezierPath(roundedRect: sel, xRadius: 3, yRadius: 3); p.fill()
        giallo.setStroke(); p.lineWidth = 2; p.stroke()
        giallo.setFill()
        NSBezierPath(roundedRect: NSRect(x: sel.minX - 3, y: sel.midY - 9, width: 6, height: 18), xRadius: 2, yRadius: 2).fill()
        NSGraphicsContext.restoreGraphicsState()
        // segnalini bianchi: linea sulla barra e bandierina sopra
        for s in segni {
            let fa = ora - s
            guard fa >= 0, fa <= visibile else { continue }
            let xx = x(fa)
            NSColor.white.setFill()
            NSRect(x: xx - 1, y: barra.minY, width: 2, height: barra.height).fill()
            let flag = NSBezierPath()
            flag.move(to: NSPoint(x: xx - 6, y: barra.minY - 12)); flag.line(to: NSPoint(x: xx + 6, y: barra.minY - 12))
            flag.line(to: NSPoint(x: xx, y: barra.minY - 2)); flag.close(); flag.fill()
        }
        // trick: puntini gialli sopra la barra
        for tk in trick {
            let fa = ora - tk
            guard fa >= 0, fa <= visibile else { continue }
            let c = NSRect(x: x(fa) - 5, y: barra.minY - 11, width: 10, height: 10)
            giallo.setFill(); NSBezierPath(ovalIn: c).fill()
            NSColor.black.setStroke(); let o = NSBezierPath(ovalIn: c); o.lineWidth = 1; o.stroke()
        }
        // adesso
        NSColor.white.setFill()
        NSRect(x: barra.maxX - 1, y: barra.minY - 5, width: 2, height: barra.height + 10).fill()
        let attT: [NSAttributedString.Key: Any] = [.font: NSFont.monospacedSystemFont(ofSize: 10, weight: .regular), .foregroundColor: NSColor(white: 0.42, alpha: 1)]
        // etichette a valori tondi: 10 s → ogni 5, 20 e 30 s → ogni 10, 60 s → ogni 20
        let ogni = vista <= 10 ? 5.0 : vista <= 30 ? 10.0 : 20.0
        var fe = vista
        while fe >= 0 {
            let s = NSAttributedString(string: fe == 0 ? "now" : String(format: "-%.0f s", fe), attributes: attT)
            let xx = x(fe)
            s.draw(at: NSPoint(x: fe == vista ? xx : fe == 0 ? xx - s.size().width : xx - s.size().width / 2, y: barra.maxY + 7))
            fe -= ogni
        }
    }

    /// Il pezzo resta dentro la memoria e dentro quello che c'è.
    private func limita(_ s: Double) -> Double { min(max(s, lungo), max(lungo, min(memoria, durata))) }
    private func segnoVicino(_ p: NSPoint) -> Int? {
        let ora = adesso()
        return segni.indices.filter { abs(x(ora - segni[$0]) - p.x) <= 7 }.min { abs(x(ora - segni[$0]) - p.x) < abs(x(ora - segni[$1]) - p.x) }
    }

    override func mouseDown(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        if let z = tastiZoom.first(where: { $0.1.insetBy(dx: -3, dy: -3).contains(p) }) { vista = z.0; return }
        if let f = tastiFattore.first(where: { $0.1.insetBy(dx: -3, dy: -3).contains(p) }) { fattore = f.0; sceltaFattore(f.0); return }
        if tastoClip.insetBy(dx: -3, dy: -3).contains(p) { if durata >= 2 { salvaClip() }; return }
        guard p.y > barra.minY - 16 else { return }
        inMano = true
        let ora = adesso()
        if let i = segnoVicino(p) { presa = .segno(i, p.x); return }
        // trick: clic sul puntino = slow-mo centrato sul trick
        if let tk = trick.first(where: { abs(x(ora - $0) - p.x) <= 8 && p.y < barra.minY + 4 }) {
            inMano = false; presa = nil
            scelto = limita(ora - tk + lungo / 2); azione(scelto); return
        }
        if !attivo && abs(p.x - x(scelto)) <= 8 { presa = .bordo; return }
        presa = .sposta
        scelto = limita(fa(p.x))
    }
    override func mouseDragged(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        switch presa {
        case .bordo:
            // il bordo destro resta dov'è (di solito "adesso"): cambia la durata
            let fine = scelto - lungo
            let nuovo = min(max(fa(p.x), fine + 2), min(memoria, fine + 30))
            lungo = (nuovo - fine).rounded(); scelto = fine + lungo
        case .sposta: scelto = limita(fa(p.x))
        case .segno(let i, _):
            guard i < segni.count else { return }
            segni[i] = adesso() - min(max(fa(p.x), 0), min(memoria, durata)); needsDisplay = true
        case nil: break
        }
    }
    override func mouseUp(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        defer { inMano = false; presa = nil }
        switch presa {
        case .bordo: Rallenty.secondi = lungo
        case .sposta: sceltaManuale = true; needsDisplay = true    // scegli solo il punto; lo slow-mo parte col tasto
        case .segno(let i, let x0):
            // clic senza spostarlo = slow-mo centrato sul segnalino
            if abs(p.x - x0) < 3, i < segni.count { inMano = false; scelto = limita(adesso() - segni[i] + lungo / 2); azione(scelto) }
        case nil: break
        }
    }
    override func rightMouseDown(with e: NSEvent) {
        if let i = segnoVicino(convert(e.locationInWindow, from: nil)) { segni.remove(at: i); needsDisplay = true }
    }
    override func scrollWheel(with e: NSEvent) {
        let d = e.scrollingDeltaY
        guard abs(d) > (e.hasPreciseScrollingDeltas ? 4 : 0.5) else { return }
        let i = Self.zoom.firstIndex { abs($0 - vista) < 0.5 } ?? Self.zoom.count - 1
        vista = Self.zoom[min(max(i + (d > 0 ? -1 : 1), 0), Self.zoom.count - 1)]
    }
    private var pinch = 0.0
    override func magnify(with e: NSEvent) {
        pinch += e.magnification
        guard abs(pinch) > 0.25 else { return }
        let i = Self.zoom.firstIndex { abs($0 - vista) < 0.5 } ?? Self.zoom.count - 1
        vista = Self.zoom[min(max(i + (pinch > 0 ? -1 : 1), 0), Self.zoom.count - 1)]
        pinch = 0
    }
    override func resetCursorRects() {
        addCursorRect(NSRect(x: x(scelto) - 8, y: barra.minY - 4, width: 16, height: barra.height + 8), cursor: .resizeLeftRight)
        for (_, q) in tastiZoom + tastiFattore { addCursorRect(q, cursor: .pointingHand) }
        addCursorRect(tastoClip, cursor: .pointingHand)
    }
    /// Prova: zoom da riga di comando.
    func provaZoom(_ z: Double) { vista = z }
}

/// Tasto grande del banco: nome, tasto e una riga di stato sotto.
final class TastoRegia: NSView {
    private let nome = NSTextField(labelWithString: ""), tasto = NSTextField(labelWithString: ""), sotto = NSTextField(labelWithString: "")
    private let azione: () -> Void
    var acceso: NSColor? { didSet { colora() } }
    var abilitato = true { didSet { alphaValue = abilitato ? 1 : 0.4 } }
    var stato: String { get { sotto.stringValue } set { if sotto.stringValue != newValue { sotto.stringValue = newValue } } }
    var titolo: String { get { nome.stringValue } set { if nome.stringValue != newValue { nome.stringValue = newValue } } }

    init(_ n: String, _ k: String, aiuto: String, _ a: @escaping () -> Void) {
        azione = a
        super.init(frame: .zero)
        toolTip = aiuto
        wantsLayer = true; layer?.cornerRadius = 9; layer?.borderWidth = 1
        nome.stringValue = n; nome.font = .systemFont(ofSize: 17, weight: .bold)
        tasto.stringValue = " " + k + " "; tasto.font = .monospacedSystemFont(ofSize: 10.5, weight: .semibold)
        tasto.textColor = NSColor(white: 0.6, alpha: 1)
        tasto.wantsLayer = true; tasto.layer?.borderWidth = 1; tasto.layer?.cornerRadius = 4
        tasto.layer?.borderColor = NSColor(white: 1, alpha: 0.2).cgColor
        sotto.font = .monospacedSystemFont(ofSize: 11.5, weight: .regular); sotto.lineBreakMode = .byTruncatingTail
        sotto.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        for v in [nome, tasto, sotto] { v.translatesAutoresizingMaskIntoConstraints = false; addSubview(v) }
        NSLayoutConstraint.activate([
            nome.topAnchor.constraint(equalTo: topAnchor, constant: 10), nome.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 12),
            tasto.centerYAnchor.constraint(equalTo: nome.centerYAnchor), tasto.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -10),
            sotto.topAnchor.constraint(equalTo: nome.bottomAnchor, constant: 5), sotto.leadingAnchor.constraint(equalTo: nome.leadingAnchor),
            sotto.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -10),
            heightAnchor.constraint(equalToConstant: 72),
        ])
        colora()
    }
    required init?(coder: NSCoder) { fatalError() }
    private func colora() {
        let c = acceso
        layer?.backgroundColor = (c.map { $0.blended(withFraction: 0.78, of: NSColor(white: 0.08, alpha: 1)) } ?? NSColor(white: 0.15, alpha: 1))?.cgColor
        layer?.borderColor = (c ?? NSColor(white: 0.24, alpha: 1)).cgColor
        nome.textColor = c ?? NSColor(white: 0.93, alpha: 1)
        sotto.textColor = c != nil ? NSColor(white: 0.85, alpha: 1) : NSColor(white: 0.55, alpha: 1)
    }
    override func hitTest(_ p: NSPoint) -> NSView? { frame.contains(p) ? self : nil }
    override func mouseDown(with e: NSEvent) { if abilitato { alphaValue = 0.7 } }
    override func mouseUp(with e: NSEvent) {
        alphaValue = abilitato ? 1 : 0.4
        if abilitato, bounds.contains(convert(e.locationInWindow, from: nil)) { azione() }
    }
}

final class Regia: NSView {
    let raw = MonitorRegia("RAW", "from the goggles · lowest delay")
    let uscita = MonitorRegia("OUTPUT", "goes to OBS, recording and live")
    let striscia = StrisciaReplay()
    let fila = NSStackView()
    let livello = NSLevelIndicator()
    let stato = NSTextField(labelWithString: "")

    init() {
        super.init(frame: .zero)
        wantsLayer = true; layer?.backgroundColor = NSColor(white: 0.07, alpha: 1).cgColor
        let monitor = NSStackView(views: [raw, uscita]); monitor.distribution = .fillEqually; monitor.spacing = 10
        livello.levelIndicatorStyle = .continuousCapacity
        livello.minValue = 0; livello.maxValue = 1; livello.warningValue = 0.8; livello.criticalValue = 0.97
        let eAudio = NSTextField(labelWithString: "AUDIO"); eAudio.font = .monospacedSystemFont(ofSize: 10.5, weight: .semibold)
        eAudio.textColor = NSColor(white: 0.5, alpha: 1)
        let audio = NSStackView(views: [eAudio, livello]); audio.orientation = .vertical; audio.alignment = .leading; audio.spacing = 6
        audio.edgeInsets = NSEdgeInsets(top: 0, left: 12, bottom: 0, right: 12)
        audio.wantsLayer = true; audio.layer?.cornerRadius = 9; audio.layer?.backgroundColor = NSColor(white: 0.11, alpha: 1).cgColor
        audio.toolTip = "Live stream audio: microphone and music"
        audio.widthAnchor.constraint(equalToConstant: 140).isActive = true
        livello.widthAnchor.constraint(equalToConstant: 116).isActive = true
        fila.orientation = .horizontal; fila.distribution = .fill; fila.spacing = 10; fila.alignment = .centerY
        fila.addArrangedSubview(audio)
        audio.heightAnchor.constraint(equalToConstant: 72).isActive = true
        stato.font = .monospacedSystemFont(ofSize: 11.5, weight: .regular); stato.textColor = NSColor(white: 0.55, alpha: 1)
        stato.lineBreakMode = .byTruncatingTail
        stato.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        for v in [monitor, striscia, fila, stato] as [NSView] { v.translatesAutoresizingMaskIntoConstraints = false; addSubview(v) }
        let alti = [raw, uscita].map { $0.riquadro.heightAnchor.constraint(equalTo: $0.riquadro.widthAnchor, multiplier: 0.75) }
        alti.forEach { $0.priority = .defaultHigh }
        NSLayoutConstraint.activate(alti + [
            monitor.topAnchor.constraint(equalTo: topAnchor, constant: 10),
            monitor.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 12), monitor.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -12),
            striscia.topAnchor.constraint(equalTo: monitor.bottomAnchor, constant: 10),
            striscia.leadingAnchor.constraint(equalTo: monitor.leadingAnchor), striscia.trailingAnchor.constraint(equalTo: monitor.trailingAnchor),
            striscia.heightAnchor.constraint(equalToConstant: 104),
            fila.topAnchor.constraint(equalTo: striscia.bottomAnchor, constant: 10),
            fila.leadingAnchor.constraint(equalTo: monitor.leadingAnchor), fila.trailingAnchor.constraint(equalTo: monitor.trailingAnchor),
            stato.topAnchor.constraint(equalTo: fila.bottomAnchor, constant: 10),
            stato.leadingAnchor.constraint(equalTo: monitor.leadingAnchor, constant: 2), stato.trailingAnchor.constraint(equalTo: monitor.trailingAnchor),
            stato.bottomAnchor.constraint(lessThanOrEqualTo: bottomAnchor, constant: -10),
        ])
        let basso = stato.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -10); basso.priority = .defaultLow; basso.isActive = true
    }
    required init?(coder: NSCoder) { fatalError() }

    /// I tasti grandi vanno prima del livello audio.
    func aggiungi(_ t: TastoRegia) {
        let primo = fila.arrangedSubviews.first as? TastoRegia
        fila.insertArrangedSubview(t, at: fila.arrangedSubviews.count - 1)
        if let p = primo { t.widthAnchor.constraint(equalTo: p.widthAnchor).isActive = true }
    }
    override func mouseDown(with e: NSEvent) { if e.clickCount == 2 { window?.toggleFullScreen(nil) } }
}
