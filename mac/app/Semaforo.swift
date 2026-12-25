import AppKit

// Semaforo della schermata d'attesa (idea di Ivan, 24 dic 2026): dice quando accendere la O4.
// Rosso = goggles non collegati, giallo = si stanno preparando, verde = pronti. Solo nella finestra, mai in uscita.
enum Luce: Equatable {
    case spenta, rosso(String), giallo(String), verde(String)

    static let accendi = "Ready. Turn on the O4"
    static let aspetta = "Getting ready. Keep the O4 off"
    static let riaccendi = "Turn the O4 off and on"
    static let riprende = "Reconnecting. Leave the O4 on"
    static let staccati = "Goggles not connected"
    static let controlla = "Check the goggles"

    /// `sulCavo`: ci sono goggles DJI sull'USB. `tapInArrivo`: il G3 sta ancora caricando IM-TAP (si riavvia il suo
    /// video, quindi la O4 va accesa dopo). `s.pronto` lo mette Ricevitore solo quando i goggles hanno risposto davvero.
    static func scegli(_ s: Statistiche, integra: Bool, scollegata: Bool, sulCavo: Bool, tapInArrivo: Bool) -> Luce {
        if s.via == .demo || s.stato == .video || (integra && scollegata) { return .spenta }
        if integra && s.via == .imtap {
            // qui la O4 è già accesa e va riagganciata: "tienila spenta" direbbe il contrario del testo sotto
            if sulCavo && s.erroreUsb.lowercased().contains("off and on") { return .giallo(riaccendi) }
            if s.stato == .attesa { return s.erroreUsb.contains("fast USB connected") || s.erroreUsb.contains("waiting for the drone link") ? .verde(accendi) : .giallo(aspetta) }
            if !sulCavo { return .rosso(staccati) }
            // appena attaccati adb non risponde ancora: non è un guasto
            return s.erroreUsb.isEmpty || s.erroreUsb.contains("don't answer") || s.erroreUsb.contains("disconnected") ? .giallo(aspetta) : .rosso(controlla)
        }
        if tapInArrivo { return .giallo(aspetta) }
        if s.pronto && s.stato != .senzaRete { return .verde(accendi) }
        if s.stato == .senzaRete && !sulCavo { return .rosso(staccati) }
        return .giallo(aspetta)
    }
}

/// I G3 mentre si avviano spariscono dal cavo due volte per 1-2 s (accensione di adb, 24 dic 2026: 11:05:29 e 11:05:38) e
/// IM-TAP riavvia il loro video: senza filtro la schermata ballava tra verde, rosso e giallo. Il rosso arriva solo se i
/// goggles mancano da `perStaccati` s, il verde solo se regge da `perPronti` s e, una volta acceso, non cade per un attimo.
struct FiltroLuce {
    static let perStaccati = 5.0, perPronti = 4.0, perCadere = 4.0, perRipresa = 20.0
    private(set) var luce = Luce.spenta
    private var vistiAl = -1e9, verdeDal: Double?, maleDal: Double?
    private var videoAl: Double?, caduto = false, tornatoDal: Double?      // caduto = cavo mancato dopo il video

    mutating func passo(_ grezza: Luce, sulCavo: Bool, video: Bool, ora: Double) -> Luce {
        let staccati = Luce.rosso(Luce.staccati), aspetta = Luce.giallo(Luce.aspetta), accendi = Luce.verde(Luce.accendi)
        if sulCavo { vistiAl = ora }
        if video { videoAl = ora; caduto = false; tornatoDal = nil }
        else if videoAl != nil && (!sulCavo || grezza == staccati) { caduto = true }
        guard grezza != .spenta else { verdeDal = nil; maleDal = nil; luce = .spenta; return luce }
        var g = grezza
        if g == accendi { if verdeDal == nil { verdeDal = ora } } else { verdeDal = nil }
        if g == staccati && ora - vistiAl < Self.perStaccati { g = aspetta }
        // Il video c'era e il cavo è caduto: la O4 è accesa e magari in volo. Non si dice né di spegnerla né di accenderla.
        if caduto, let v = videoAl {
            if g == staccati { tornatoDal = nil; if ora - v > 60 { videoAl = nil; caduto = false } }     // staccati a lungo: poi è un avvio normale
            else {
                if sulCavo && tornatoDal == nil { tornatoDal = ora }
                if ora - (tornatoDal ?? ora) < Self.perRipresa { if g == aspetta || g == accendi { luce = .giallo(Luce.riprende); return luce } }
                else { videoAl = nil; caduto = false }
            }
        }
        if g == accendi {
            maleDal = nil
            if luce != g && ora - verdeDal! < Self.perPronti { g = aspetta }
        } else if luce == accendi && g == aspetta {
            if maleDal == nil { maleDal = ora }
            if ora - maleDal! < Self.perCadere { g = luce }
        } else { maleDal = nil }
        luce = g
        return luce
    }
}

/// Una capsula scura con bordo sottile, una luce sola e la scritta (alleggerito su richiesta di Ivan, 24 dic 2026).
final class Semaforo: NSView {
    var luce = Luce.spenta {
        didSet {
            guard luce != oldValue else { return }
            isHidden = luce == .spenta; invalidateIntrinsicContentSize(); needsDisplay = true; setAccessibilityLabel(testo)
        }
    }
    private var testo: String { switch luce { case .spenta: return ""; case .rosso(let t), .giallo(let t), .verde(let t): return t } }
    private var colore: NSColor {
        switch luce {
        case .spenta: return .clear
        case .rosso: return NSColor(srgbRed: 1, green: 0.32, blue: 0.29, alpha: 1)
        case .giallo: return NSColor(srgbRed: 0xfe / 255, green: 0xd4 / 255, blue: 0x01 / 255, alpha: 1)
        case .verde: return NSColor(srgbRed: 0.22, green: 0.86, blue: 0.45, alpha: 1)
        }
    }
    private var stile: [NSAttributedString.Key: Any] { [.font: NSFont.systemFont(ofSize: 18, weight: .medium), .foregroundColor: NSColor(white: 0.96, alpha: 1)] }
    private static let alone = 9.0, punto = 12.0, spazio = 13.0, bordo = 24.0     // alone = spazio attorno per la luce sfumata
    override var intrinsicContentSize: NSSize {
        let t = (testo as NSString).size(withAttributes: stile)
        return NSSize(width: ceil(t.width) + Self.punto + Self.spazio + Self.bordo * 2 + Self.alone * 2, height: 46 + Self.alone * 2)
    }
    override func draw(_ r: NSRect) {
        guard luce != .spenta, let c = NSGraphicsContext.current?.cgContext else { return }
        let b = bounds.insetBy(dx: Self.alone, dy: Self.alone), forma = NSBezierPath(roundedRect: b, xRadius: b.height / 2, yRadius: b.height / 2)
        NSColor(white: 0.09, alpha: 1).setFill(); forma.fill()
        colore.withAlphaComponent(0.07).setFill(); forma.fill()
        colore.withAlphaComponent(0.55).setStroke(); forma.lineWidth = 1; forma.stroke()
        c.saveGState()
        c.setShadow(offset: .zero, blur: 12, color: colore.withAlphaComponent(0.9).cgColor)
        colore.setFill()
        NSBezierPath(ovalIn: NSRect(x: b.minX + Self.bordo, y: b.midY - Self.punto / 2, width: Self.punto, height: Self.punto)).fill()
        c.restoreGState()
        let m = (testo as NSString).size(withAttributes: stile)
        (testo as NSString).draw(at: NSPoint(x: b.minX + Self.bordo + Self.punto + Self.spazio, y: b.midY - m.height / 2), withAttributes: stile)
    }
}
