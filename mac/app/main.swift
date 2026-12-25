// IM-LINK Mac — finestra, stato del collegamento, schermo intero.
// Uso normale: doppio clic. Prove: IM-LINK --goggles 127.0.0.1:9003 [--prova SECONDI CARTELLA]
import AppKit
import AVFoundation
import CoreImage
import UniformTypeIdentifiers

/// "0.3 (build 20261210.1950)" dal pacchetto; "prova" se lanciata fuori dall'app.
let versione: String = {
    let i = Bundle.main.infoDictionary
    guard let v = i?["CFBundleShortVersionString"] as? String else { return "prova" }
    return "\(v) (build \(i?["CFBundleVersion"] as? String ?? "?"))"
}()

let giallo = NSColor(srgbRed: 0xfe / 255, green: 0xd4 / 255, blue: 0x01 / 255, alpha: 1)

/// Riceve le immagini decodificate e le mostra subito, senza orologio di riproduzione.
final class Schermo {
    let strato = AVSampleBufferDisplayLayer()
    private let lucchetto = NSLock()
    private var contate = 0
    private var ultima: CVPixelBuffer?
    private var ritardi: [Double] = []
    var arrivo = 0.0                      // scritto e letto solo dal thread di decodifica
    private var formato: CMVideoFormatDescription?
    private let lucchettoStrato = NSLock()

    init() {
        strato.videoGravity = .resizeAspect
        strato.backgroundColor = NSColor.black.cgColor
    }

    /// Conta un fotogramma ricevuto (per fps e ritardo), anche se a schermo va l'uscita.
    func conta(_ pb: CVPixelBuffer) {
        lucchetto.lock()
        contate += 1
        ultima = pb
        let r = adesso() - arrivo
        if ritardi.count < 100_000 { ritardi.append(r) }
        ritardoMedio = ritardoMedio == 0 ? r : ritardoMedio * 0.97 + r * 0.03
        lucchetto.unlock()
    }
    private var ritardoMedio = 0.0
    var ritardoRecente: Double { lucchetto.lock(); defer { lucchetto.unlock() }; return ritardoMedio }

    /// Mette l'immagine a schermo subito (chiamata dal thread di decodifica o da quello dell'uscita).
    func mostra(_ pb: CVPixelBuffer) {
        lucchettoStrato.lock(); defer { lucchettoStrato.unlock() }
        if formato == nil || !CMVideoFormatDescriptionMatchesImageBuffer(formato!, imageBuffer: pb) {
            formato = nil
            CMVideoFormatDescriptionCreateForImageBuffer(allocator: nil, imageBuffer: pb, formatDescriptionOut: &formato)
        }
        guard let f = formato else { return }
        var tempi = CMSampleTimingInfo(duration: .invalid, presentationTimeStamp: CMClockGetTime(CMClockGetHostTimeClock()),
                                       decodeTimeStamp: .invalid)
        var sb: CMSampleBuffer?
        CMSampleBufferCreateReadyWithImageBuffer(allocator: nil, imageBuffer: pb, formatDescription: f,
                                                 sampleTiming: &tempi, sampleBufferOut: &sb)
        guard let b = sb else { return }
        if let a = CMSampleBufferGetSampleAttachmentsArray(b, createIfNecessary: true) as? [NSMutableDictionary] {
            a.first?[kCMSampleAttachmentKey_DisplayImmediately as NSString] = true
        }
        if strato.status == .failed || !strato.isReadyForMoreMediaData { strato.flush() }
        strato.enqueue(b)
    }

    var immagini: Int { lucchetto.lock(); defer { lucchetto.unlock() }; return contate }
    /// Larghezza e altezza dell'ultima immagine ricevuta (per l'OSD).
    var misura: (Int, Int)? {
        lucchetto.lock(); defer { lucchetto.unlock() }
        return ultima.map { (CVPixelBufferGetWidth($0), CVPixelBufferGetHeight($0)) }
    }
    func perProva() -> (CVPixelBuffer?, [Double]) { lucchetto.lock(); defer { lucchetto.unlock() }; return (ultima, ritardi) }
}

final class Vista: NSView {
    let schermo: Schermo
    let attesa = NSStackView(), scena = Animazione(), semaforo = Semaforo()
    let titolo = NSTextField(labelWithString: "")
    let aiuto = NSTextField(wrappingLabelWithString: "")
    var aiutoStile = NSParagraphStyle()
    private var barraInBasso: [NSLayoutConstraint] = [], barraAlCentro: [NSLayoutConstraint] = []
    let barra = NSView()
    let pallino = NSView()
    let dati = NSTextField(labelWithString: "")
    let rec = NSTextField(labelWithString: "")
    let messaggio = NSTextField(labelWithString: "")
    // OSD (dal 16 dic 2026): dati negli angoli sopra il video, come l'OSD dei goggles. Solo nella finestra:
    // non va mai nell'uscita, nelle registrazioni, in OBS o nella diretta.
    let osdAS = NSTextField(labelWithString: ""), osdAD = NSTextField(labelWithString: "")
    let osdBS = NSTextField(labelWithString: ""), osdBD = NSTextField(labelWithString: "")
    var osd = true { didSet { [osdAS, osdAD, osdBS, osdBD].forEach { $0.isHidden = !osd } } }
    /// Barra comandi in basso al centro: si nasconde dopo 3 s senza movimenti del mouse.
    let comandi = NSVisualEffectView(), filaComandi = NSStackView()
    var comandiFissi = false
    var tastoD: () -> Void = {}
    /// Goggles collegati ma drone spento: resta l'ultima immagine, scurita, con la scritta PAUSED.
    let velo = NSView(), cartelloPausa = NSTextField(labelWithString: "")
    private var nascondiComandi: DispatchWorkItem?

    init(_ s: Schermo) {
        schermo = s
        super.init(frame: NSRect(x: 0, y: 0, width: 960, height: 720))
        wantsLayer = true
        layer?.backgroundColor = NSColor.black.cgColor
        layer?.addSublayer(s.strato)

        let logo = NSImageView()
        logo.image = Bundle.main.image(forResource: "logo")
        logo.wantsLayer = true
        logo.layer?.cornerRadius = 45
        logo.layer?.masksToBounds = true
        logo.widthAnchor.constraint(equalToConstant: 90).isActive = true
        logo.heightAnchor.constraint(equalToConstant: 90).isActive = true
        logo.imageScaling = .scaleProportionallyUpOrDown
        let nome = NSTextField(labelWithString: "")
        let titoloApp = NSMutableAttributedString(string: "IM-LINK", attributes: [.foregroundColor: giallo])
        titoloApp.append(NSAttributedString(string: " Mac", attributes: [.foregroundColor: NSColor.white]))
        nome.font = .systemFont(ofSize: 34, weight: .heavy); nome.textColor = giallo
        titoloApp.addAttribute(.font, value: NSFont.systemFont(ofSize: 34, weight: .heavy), range: NSRange(location: 0, length: titoloApp.length))
        nome.attributedStringValue = titoloApp
        let ver = NSTextField(labelWithString: "version " + versione)
        ver.font = .monospacedDigitSystemFont(ofSize: 11, weight: .regular); ver.textColor = NSColor(white: 0.5, alpha: 1)
        titolo.font = .systemFont(ofSize: 19, weight: .semibold); titolo.textColor = .white
        titolo.alignment = .center
        aiuto.font = .systemFont(ofSize: 14); aiuto.textColor = NSColor(white: 0.62, alpha: 1)
        aiuto.alignment = .center; aiuto.isSelectable = false
        aiuto.preferredMaxLayoutWidth = 440
        aiuto.widthAnchor.constraint(equalToConstant: 440).isActive = true
        let stile = NSMutableParagraphStyle(); stile.alignment = .center; stile.lineSpacing = 3
        aiutoStile = stile
        attesa.orientation = .vertical; attesa.alignment = .centerX; attesa.spacing = 10
        semaforo.isHidden = true
        [logo, nome, ver, scena, semaforo, titolo, aiuto].forEach(attesa.addArrangedSubview)
        attesa.setCustomSpacing(18, after: semaforo)
        attesa.setCustomSpacing(10, after: logo)
        attesa.setCustomSpacing(2, after: nome)
        attesa.setCustomSpacing(20, after: ver)
        attesa.setCustomSpacing(20, after: scena)
        attesa.translatesAutoresizingMaskIntoConstraints = false
        addSubview(attesa)

        barra.wantsLayer = true
        barra.layer?.backgroundColor = NSColor(white: 0.12, alpha: 0.85).cgColor
        barra.layer?.cornerRadius = 15
        pallino.wantsLayer = true; pallino.layer?.cornerRadius = 5
        dati.font = .monospacedDigitSystemFont(ofSize: 13, weight: .medium); dati.textColor = .white
        dati.lineBreakMode = .byTruncatingTail
        dati.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        for v in [barra, pallino, dati] { v.translatesAutoresizingMaskIntoConstraints = false }
        barra.addSubview(pallino); barra.addSubview(dati); addSubview(barra)
        rec.font = .monospacedDigitSystemFont(ofSize: 15, weight: .bold); rec.textColor = .white
        rec.wantsLayer = true; rec.drawsBackground = true; rec.backgroundColor = .systemRed
        rec.layer?.cornerRadius = 6; rec.layer?.masksToBounds = true
        rec.translatesAutoresizingMaskIntoConstraints = false; rec.isHidden = true
        addSubview(rec)
        messaggio.font = .systemFont(ofSize: 15, weight: .semibold); messaggio.textColor = .black
        messaggio.wantsLayer = true; messaggio.drawsBackground = true; messaggio.backgroundColor = giallo
        messaggio.translatesAutoresizingMaskIntoConstraints = false; messaggio.isHidden = true
        addSubview(messaggio)
        for (l, destra) in [(osdAS, false), (osdAD, true), (osdBS, false), (osdBD, true)] {
            l.maximumNumberOfLines = 4; l.alignment = destra ? .right : .left
            l.translatesAutoresizingMaskIntoConstraints = false; addSubview(l)
        }
        velo.wantsLayer = true; velo.layer?.backgroundColor = NSColor(white: 0, alpha: 0.55).cgColor; velo.isHidden = true
        cartelloPausa.alignment = .center; cartelloPausa.maximumNumberOfLines = 2; cartelloPausa.isHidden = true
        let ombra = NSShadow(); ombra.shadowColor = .black; ombra.shadowBlurRadius = 4
        let par = NSMutableParagraphStyle(); par.alignment = .center; par.lineSpacing = 6
        let cp = NSMutableAttributedString(string: "❚❚ PAUSED", attributes: [.font: NSFont.monospacedSystemFont(ofSize: 26, weight: .bold),
                                                                         .foregroundColor: NSColor.white, .shadow: ombra, .paragraphStyle: par])
        cp.append(NSAttributedString(string: "\nGoggles connected · waiting for the drone", attributes: [.font: NSFont.monospacedSystemFont(ofSize: 13, weight: .semibold),
                                                                         .foregroundColor: NSColor(white: 0.8, alpha: 1), .shadow: ombra, .paragraphStyle: par]))
        cartelloPausa.attributedStringValue = cp
        for v in [velo, cartelloPausa] { v.translatesAutoresizingMaskIntoConstraints = false; addSubview(v, positioned: .below, relativeTo: osdAS) }
        NSLayoutConstraint.activate([
            velo.leadingAnchor.constraint(equalTo: leadingAnchor), velo.trailingAnchor.constraint(equalTo: trailingAnchor),
            velo.topAnchor.constraint(equalTo: topAnchor), velo.bottomAnchor.constraint(equalTo: bottomAnchor),
            cartelloPausa.centerXAnchor.constraint(equalTo: centerXAnchor), cartelloPausa.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        comandi.material = .hudWindow; comandi.blendingMode = .withinWindow; comandi.state = .active
        comandi.wantsLayer = true; comandi.layer?.cornerRadius = 10; comandi.layer?.masksToBounds = true
        comandi.appearance = NSAppearance(named: .darkAqua)
        filaComandi.orientation = .horizontal; filaComandi.spacing = 14; filaComandi.alignment = .centerY
        filaComandi.edgeInsets = NSEdgeInsets(top: 0, left: 14, bottom: 0, right: 14)
        for v in [comandi, filaComandi] { v.translatesAutoresizingMaskIntoConstraints = false }
        comandi.addSubview(filaComandi); addSubview(comandi)
        NSLayoutConstraint.activate([
            osdAS.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 14), osdAS.topAnchor.constraint(equalTo: topAnchor, constant: 10),
            osdAD.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -14), osdAD.topAnchor.constraint(equalTo: topAnchor, constant: 10),
            osdBS.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 14), osdBS.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -12),
            osdBD.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -14), osdBD.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -12),
            comandi.centerXAnchor.constraint(equalTo: centerXAnchor), comandi.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -14),
            comandi.heightAnchor.constraint(equalToConstant: 34),
            comandi.leadingAnchor.constraint(greaterThanOrEqualTo: osdBS.trailingAnchor, constant: 10).withPriority(.defaultLow),
            filaComandi.leadingAnchor.constraint(equalTo: comandi.leadingAnchor), filaComandi.trailingAnchor.constraint(equalTo: comandi.trailingAnchor),
            filaComandi.topAnchor.constraint(equalTo: comandi.topAnchor), filaComandi.bottomAnchor.constraint(equalTo: comandi.bottomAnchor),
        ])
        let larga = scena.widthAnchor.constraint(equalTo: widthAnchor, multiplier: 0.46)
        larga.priority = .defaultLow
        NSLayoutConstraint.activate([
            attesa.centerXAnchor.constraint(equalTo: centerXAnchor),
            scena.heightAnchor.constraint(equalTo: scena.widthAnchor, multiplier: Animazione.alto / Animazione.largo),
            scena.widthAnchor.constraint(lessThanOrEqualTo: widthAnchor, multiplier: 0.9),
            scena.heightAnchor.constraint(lessThanOrEqualTo: heightAnchor, multiplier: 0.34),
            larga,
            attesa.centerYAnchor.constraint(equalTo: centerYAnchor),
            barra.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -16),
            barra.heightAnchor.constraint(equalToConstant: 30),
            barra.leadingAnchor.constraint(greaterThanOrEqualTo: leadingAnchor, constant: 14),
            barra.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor, constant: -14),
            attesa.bottomAnchor.constraint(lessThanOrEqualTo: barra.topAnchor, constant: -20),
            pallino.leadingAnchor.constraint(equalTo: barra.leadingAnchor, constant: 12),
            pallino.centerYAnchor.constraint(equalTo: barra.centerYAnchor),
            pallino.widthAnchor.constraint(equalToConstant: 10),
            pallino.heightAnchor.constraint(equalToConstant: 10),
            dati.leadingAnchor.constraint(equalTo: pallino.trailingAnchor, constant: 8),
            dati.trailingAnchor.constraint(equalTo: barra.trailingAnchor, constant: -12),
            dati.centerYAnchor.constraint(equalTo: barra.centerYAnchor),
            rec.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -14),
            rec.topAnchor.constraint(equalTo: topAnchor, constant: 36),
            messaggio.centerXAnchor.constraint(equalTo: centerXAnchor),
            messaggio.topAnchor.constraint(equalTo: topAnchor, constant: 36),
        ])
        // Barra di stato: al centro in basso nella schermata d'attesa, in basso a sinistra sul video.
        barraInBasso = [barra.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 14)]
        barraAlCentro = [barra.centerXAnchor.constraint(equalTo: centerXAnchor)]
        NSLayoutConstraint.activate(barraAlCentro)
    }
    required init?(coder: NSCoder) { fatalError() }

    override func layout() {
        super.layout()
        CATransaction.begin(); CATransaction.setDisableActions(true)
        schermo.strato.frame = bounds
        CATransaction.commit()
    }
    /// Animazione all'avvio. Alla fine compaiono insieme le scritte e il disegno dei goggles.
    private(set) var apertura: Apertura?
    func apri() {
        let pezzi = attesa.arrangedSubviews
        let a = Apertura(logo: pezzi[0], titolo: pezzi[1], immagine: Bundle.main.image(forResource: "logo"))
        a.frame = bounds; a.autoresizingMask = [.width, .height]
        pezzi.forEach { $0.alphaValue = 0 }
        addSubview(a)
        apertura = a
        a.avvia { [weak self] in
            guard let s = self else { return }
            s.apertura = nil
            pezzi[0].alphaValue = 1; pezzi[1].alphaValue = 1
            s.scena.accesa = !s.attesa.isHidden
            NSAnimationContext.runAnimationGroup { g in
                g.duration = 0.6
                pezzi.dropFirst(2).forEach { $0.animator().alphaValue = 1 }
            }
        }
    }
    func barraSulVideo(_ v: Bool) {
        NSLayoutConstraint.deactivate(v ? barraAlCentro : barraInBasso)
        NSLayoutConstraint.activate(v ? barraInBasso : barraAlCentro)
    }

    func spiega(_ t: String, _ a: String) {
        titolo.stringValue = t
        aiuto.attributedStringValue = NSAttributedString(string: a, attributes: [
            .paragraphStyle: aiutoStile, .font: aiuto.font!, .foregroundColor: aiuto.textColor!])
    }

    private var nascondi: DispatchWorkItem?
    func avviso(_ t: String) {
        messaggio.stringValue = "  " + t + "  "
        messaggio.isHidden = false
        nascondi?.cancel()
        let w = DispatchWorkItem { [weak self] in self?.messaggio.isHidden = true }
        nascondi = w
        DispatchQueue.main.asyncAfter(deadline: .now() + 4, execute: w)
    }
    override var acceptsFirstResponder: Bool { true }
    override func mouseDown(with e: NSEvent) { if e.clickCount == 2 { window?.toggleFullScreen(nil) } }
    /// D: vecchio tasto del pannello, resta come alternativa a Tab.
    override func keyDown(with e: NSEvent) {
        if e.charactersIgnoringModifiers == "d", e.modifierFlags.intersection(.deviceIndependentFlagsMask).isEmpty { tastoD() }
        else { super.keyDown(with: e) }
    }

    // MARK: OSD e barra comandi

    /// Righe dell'OSD: monospace, bianco con ombra nera, la prima più grande.
    static func righe(_ r: [(String, NSColor)], destra: Bool) -> NSAttributedString {
        let ombra = NSShadow(); ombra.shadowColor = NSColor(white: 0, alpha: 0.9); ombra.shadowBlurRadius = 3; ombra.shadowOffset = NSSize(width: 0, height: -1)
        let par = NSMutableParagraphStyle(); par.alignment = destra ? .right : .left; par.lineSpacing = 2
        let s = NSMutableAttributedString()
        for (k, (testo, colore)) in r.enumerated() {
            s.append(NSAttributedString(string: (k > 0 ? "\n" : "") + testo, attributes: [
                .font: NSFont.monospacedSystemFont(ofSize: k == 0 ? 13 : 11.5, weight: k == 0 ? .bold : .semibold),
                .foregroundColor: colore, .shadow: ombra, .paragraphStyle: par]))
        }
        return s
    }
    func aggiungiComando(_ v: NSView) { filaComandi.addArrangedSubview(v) }
    func separaComandi() {
        let b = NSBox(); b.boxType = .separator
        b.heightAnchor.constraint(equalToConstant: 16).isActive = true
        filaComandi.addArrangedSubview(b)
    }
    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.mouseMoved, .mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect], owner: self))
    }
    override func mouseMoved(with e: NSEvent) { mostraComandi() }
    override func mouseEntered(with e: NSEvent) { mostraComandi() }
    func mostraComandi() {
        if comandi.alphaValue < 1 { NSAnimationContext.runAnimationGroup { $0.duration = 0.15; comandi.animator().alphaValue = 1 } }
        nascondiComandi?.cancel()
        guard !comandiFissi else { return }
        let w = DispatchWorkItem { [weak self] in
            guard let s = self else { return }
            // col mouse sopra la barra resta visibile
            if let p = s.window?.mouseLocationOutsideOfEventStream, s.comandi.frame.insetBy(dx: -10, dy: -10).contains(s.convert(p, from: nil)) {
                return s.mostraComandi()
            }
            NSAnimationContext.runAnimationGroup { $0.duration = 0.4; s.comandi.animator().alphaValue = 0 }
        }
        nascondiComandi = w
        DispatchQueue.main.asyncAfter(deadline: .now() + 3, execute: w)
    }
}

/// Pulsante della barra comandi: nome e, accanto in grigio, il suo tasto.
final class BottoneOSD: NSButton {
    private let azione: () -> Void
    let nome: String, tasto: String
    var colore: NSColor = .white { didSet { if colore != oldValue { scrivi() } } }
    var testo: String { didSet { if testo != oldValue { scrivi() } } }
    init(_ n: String, _ k: String, aiuto: String, _ a: @escaping () -> Void) {
        nome = n; testo = n; tasto = k; azione = a
        super.init(frame: .zero)
        isBordered = false; setButtonType(.momentaryChange); toolTip = aiuto
        target = self; action = #selector(premi)
        refusesFirstResponder = true
        scrivi()
    }
    required init?(coder: NSCoder) { fatalError() }
    @objc private func premi() { azione() }
    private func scrivi() {
        let s = NSMutableAttributedString(string: testo, attributes: [.font: NSFont.systemFont(ofSize: 12.5, weight: .semibold), .foregroundColor: colore])
        if !tasto.isEmpty {
            s.append(NSAttributedString(string: "  " + tasto, attributes: [.font: NSFont.monospacedSystemFont(ofSize: 10.5, weight: .medium),
                                                                          .foregroundColor: NSColor(white: 1, alpha: 0.4)]))
        }
        attributedTitle = s
    }
}

extension NSLayoutConstraint {
    func withPriority(_ p: NSLayoutConstraint.Priority) -> NSLayoutConstraint { priority = p; return self }
}

final class App: NSObject, NSApplicationDelegate {
    let rx: Ricevitore
    let schermo = Schermo()
    var finestra: NSWindow!
    var vista: Vista!
    var decoder: OpaquePointer!
    var prima = (t: adesso(), byte: 0, immagini: 0)
    var attivita: NSObjectProtocol?
    var prova: (Double, String)?
    let auto = SorgenteAuto()
    private var riagganciati = true
    private var filtroLuce = FiltroLuce(), ultimoModello: (nome: String, visto: Double)?
    let regUscita = Registratore(prefisso: "volo")
    let regOriginale = Registratore(prefisso: "originale")
    let regNativo = RegNativo()                  // IM-TAP: originale copiato senza ricompressione
    private var senzaImmagini = 0.0               // s con dati IM-TAP ma 0 immagini
    private var hevcIn = false                   // il flusso che arriva è H.265 (thread di decodifica)
    private var nascondiFino = 0.0               // ricollegamento chiesto: lo schermo resta sull'ultima immagine buona
    private var ricollegato = -100.0
    let regFinestra = RegFinestra()
    let replay = Replay()
    let miniature = Miniature()
    let rallenty = Rallenty()
    var voceGoggles: NSMenuItem?
    /// Replay in corso (rallentatore): schermo e uscite mostrano il replay, non il dal vivo.
    private var fermoSulReplay: Bool {
        var f = rallenty.attivo
        return f
    }
    let diretta = Diretta()
    let condivisione = Condivisione()
    func mostraCondivisione() {
        let c = condivisione
        pannello?.condivisione(accesa: c.acceso, indirizzo: c.indirizzo, telefoni: c.telefoni, errore: c.errore)
    }
    let diagnostica = Diagnostica()
    func mostraDiagnostica() {
        // Solo sui percorsi che usano adb/IM-TAP: Auto, Integra, IM-TAP. Sullo stock DJI liveview non serve.
        pannello?.diagnostica(diagnostica.stato, mostra: imp.auto || imp.imtap || imp.integra)
    }
    private var tasti: [NSMenuItem] = []      // scorciatoie di una sola lettera: spente mentre si scrive
    private var tutti: [Registrazione] { [regUscita, regOriginale, regNativo, regFinestra.reg] }
    let syphon = iml_syphon_new("Goggles")
    var uscita: Uscita?
    var imp = Impostazioni.carica()
    private var impThread = Impostazioni.carica()       // copia per il thread di decodifica
    private let lucchettoImp = NSLock()
    var pannello: Pannello?
    var larghezzaPannello: NSLayoutConstraint?
    let fianco = Fianco(Pannello.voci)
    private var larghezzaFianco: NSLayoutConstraint?
    // pulsanti della barra comandi sopra il video
    private var bRec: BottoneOSD!, bReplay: BottoneOSD!, bLento: BottoneOSD!, bLive: BottoneOSD!, bVista: BottoneOSD!, bPannello: BottoneOSD!
    // vista Regia (Regia.swift): 0 = OSD e Regia (W cambia), 1 = solo OSD, 2 = solo Regia
    let regia = Regia()
    private var modiFinestra = 0, inRegia = false
    private var regiaThread = false               // la regia è a schermo (letto dal thread di decodifica)
    private var bRegia: BottoneOSD!
    private var tRec: TastoRegia!, tReplay: TastoRegia!, tLento: TastoRegia!, tLive: TastoRegia!
    let esterno = SchermoEsterno()
    // prove
    private var nImmagini = 0
    private var uscitaPrec: CVPixelBuffer?
    private var ultimaUscita: CVPixelBuffer?
    private let stimatoreProva = iml_stab_new(360, 270)
    private var motoIngresso: [Double] = [], motoUscita: [Double] = []
    private var ultimoMoto = Moto()

    init(ip: String, porta: UInt16, prova: (Double, String)?) {
        rx = Ricevitore(ip: ip, porta: porta)
        rx.senzaUsb = CommandLine.arguments.contains("--goggles")   // prove coi goggles finti: il cavo non si tocca
        self.prova = prova
    }

    func applicationDidFinishLaunching(_ n: Notification) {
        menu()
        vista = Vista(schermo)
        pannello = Pannello(imp) { [unowned self] n in self.cambiaImpostazioni(n) }
        diagnostica.cambiato = { [unowned self] in self.mostraDiagnostica() }
        diagnostica.accendi(); mostraDiagnostica()
        pannello!.azioneRec = { [unowned self] in self.registra(nil) }
        pannello!.azioneReplay = { [unowned self] in self.salvaReplay(nil) }
        pannello!.azioneRallenty = { [unowned self] in self.rallenta(nil) }
        pannello!.azioneSchermo = { [unowned self] in self.finestra.toggleFullScreen(nil) }
        pannello!.azioneDiretta = { [unowned self] in self.vaiInDiretta() }
        pannello!.azioneChiave = { [unowned self] in _ = self.chiediChiave() }
        diretta.livello = { [unowned self] p in self.pannello?.livello(p); self.regia.livello.doubleValue = Double(p) }
        diretta.fallitaAudio = { [unowned self] t in self.vista.avviso(t) }
        diretta.fallita = { [unowned self] t in
            self.aggiorna()
            if self.prova != nil { return print("diretta: \(t)") }
            let a = NSAlert(); a.messageText = "Cannot go live"; a.informativeText = t.prefix(1).uppercased() + t.dropFirst() + "."; a.runModal()
        }
        pannello!.azioneCartella = { [unowned self] in self.apriCartella(nil) }
        condivisione.cambiato = { [unowned self] in self.mostraCondivisione() }
        pannello!.azioneCondividi = { [unowned self] on in
            if on { self.condivisione.accendi() } else { self.condivisione.spegni() }
            self.mostraCondivisione()
        }
        if CommandLine.arguments.contains("--condividi") { condivisione.accendi() }   // prove
        // Finestra "OSD" (dal 16 dic 2026): il video occupa tutta la finestra; il pannello a schede si apre a destra
        // con Tab e restringe il video senza coprirlo.
        let contenitore = NSView(frame: NSRect(x: 0, y: 0, width: 960, height: 720))
        let lato = pannello!.vista
        for v in [vista!, regia, lato, fianco] { v.translatesAutoresizingMaskIntoConstraints = false; contenitore.addSubview(v) }
        regia.isHidden = true
        NSLayoutConstraint.activate([
            regia.leadingAnchor.constraint(equalTo: vista.leadingAnchor), regia.trailingAnchor.constraint(equalTo: vista.trailingAnchor),
            regia.topAnchor.constraint(equalTo: vista.topAnchor), regia.bottomAnchor.constraint(equalTo: vista.bottomAnchor),
        ])
        larghezzaPannello = lato.widthAnchor.constraint(equalToConstant: 0)
        lato.isHidden = true
        larghezzaFianco = fianco.widthAnchor.constraint(equalToConstant: Fianco.larghezza)
        fianco.scelta = { [unowned self] k in
            if self.pannelloVisibile && self.pannello?.aperta == k { return self.barra(nil) }
            self.pannello?.apri(k, ricorda: self.prova == nil)
            if self.pannelloVisibile { self.segnaFianco() } else { self.barra(nil) }
        }
        NSLayoutConstraint.activate([
            vista.leadingAnchor.constraint(equalTo: contenitore.leadingAnchor),
            vista.topAnchor.constraint(equalTo: contenitore.topAnchor),
            vista.bottomAnchor.constraint(equalTo: contenitore.bottomAnchor),
            vista.trailingAnchor.constraint(equalTo: lato.leadingAnchor),
            lato.trailingAnchor.constraint(equalTo: fianco.leadingAnchor),
            fianco.trailingAnchor.constraint(equalTo: contenitore.trailingAnchor),
            fianco.topAnchor.constraint(equalTo: contenitore.topAnchor), fianco.bottomAnchor.constraint(equalTo: contenitore.bottomAnchor),
            larghezzaFianco!,
            lato.topAnchor.constraint(equalTo: contenitore.topAnchor),
            lato.bottomAnchor.constraint(equalTo: contenitore.bottomAnchor),
            larghezzaPannello!,
        ])
        finestra = NSWindow(contentRect: contenitore.frame, styleMask: [.titled, .closable, .miniaturizable, .resizable],
                            backing: .buffered, defer: false)
        finestra.title = "IM-LINK Mac " + (Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "")
        finestra.titlebarAppearsTransparent = true
        if let b = pannello?.barraSorgente {
            b.frame = NSRect(origin: .zero, size: NSSize(width: max(b.fittingSize.width, 330), height: 28))
            let alto = NSTitlebarAccessoryViewController(); alto.view = b; alto.layoutAttribute = .trailing
            finestra.addTitlebarAccessoryViewController(alto)
        }
        finestra.backgroundColor = .black
        finestra.appearance = NSAppearance(named: .darkAqua)
        finestra.collectionBehavior = .fullScreenPrimary
        finestra.contentMinSize = NSSize(width: 640, height: 420)
        finestra.contentView = contenitore
        finestra.center()
        finestra.setFrameAutosaveName("IM-LINK Mac")
        // All'avvio il pannello è chiuso; poi si ricorda l'ultima scelta. Le prove partono sempre uguali.
        if prova == nil && UserDefaults.standard.bool(forKey: "pannelloOSD") { barra(nil) }
        if prova == nil && UserDefaults.standard.object(forKey: "osd") != nil { vista.osd = UserDefaults.standard.bool(forKey: "osd") }
        // Layout (Ivan, 22 dic 2026): due scelte chiare, "One video" o "Regia", e W passa sempre dall'una all'altra.
        // Le vecchie "OSD only"/"Regia only" bloccavano W e sembravano non fare niente: diventano la scelta corrispondente.
        if prova == nil {
            inRegia = UserDefaults.standard.bool(forKey: "regia")
            let vecchio = UserDefaults.standard.integer(forKey: "modiFinestra")
            if vecchio == 1 { inRegia = false } else if vecchio == 2 { inRegia = true }
            UserDefaults.standard.set(0, forKey: "modiFinestra")
        }
        if CommandLine.arguments.contains("--regia") { inRegia = true }
        pannello!.modi(inRegia ? 1 : 0)
        pannello!.azioneModi = { [unowned self] k in self.scegliModi(k) }
        creaComandi()
        finestra.makeKeyAndOrderFront(nil)
        DispatchQueue.main.async { [unowned self] in self.pannello?.inCima() }
        NotificationCenter.default.addObserver(self, selector: #selector(schermiCambiati(_:)), name: NSApplication.didChangeScreenParametersNotification, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(schermiCambiati(_:)), name: NSWindow.didChangeScreenNotification, object: finestra)
        finestra.makeFirstResponder(vista)
        NSApp.activate(ignoringOtherApps: true)
        // Niente stop schermo e niente rallentamenti in secondo piano mentre si guarda il video.
        // Se macOS ha avviato l'app come lavoro "di sfondo" la mette sui core lenti: qui si chiede di toglierla.
        if getpriority(PRIO_DARWIN_PROCESS, 0) != 0 { setpriority(PRIO_DARWIN_PROCESS, 0, 0) }
        attivita = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleDisplaySleepDisabled, .latencyCritical],
                                                         reason: "video dal vivo")

        imp.mostraUscita = false
        if prova != nil { imp = impostazioniDiProva() }
        pannello?.imposta(imp)
        schermiCambiati(nil)
        uscita = Uscita()
        if uscita == nil { NSLog("uscita elaborata non disponibile (Metal)") }
        uscita?.logoErrore = { [unowned self] in
            self.vista.avviso("Logo not found: choose the image again")
            var n = self.imp; n.logoMio = false; n.logoFile = ""; n.logoNome = ""
            self.cambiaImpostazioni(n); self.pannello?.imposta(n)
        }
        uscita?.lutErrore = { [unowned self] e in
            print("LUT: \(e)")
            self.vista.avviso("LUT not loaded: \(e)")
            var n = self.imp; n.lut = ""
            self.cambiaImpostazioni(n); self.pannello?.imposta(n)
        }
        uscita?.aggiorna(imp)
        lucchettoImp.lock(); impThread = imp; lucchettoImp.unlock()
        uscita?.prodotta = { [unowned self] pb, t in self.uscitaPronta(pb, t) }
        if let i = CommandLine.arguments.firstIndex(of: "--scuoti"), i + 1 < CommandLine.arguments.count {
            uscita?.scossaProva = Double(CommandLine.arguments[i + 1]) ?? 1
        }
        if CommandLine.arguments.contains("--virate") { uscita?.panProva = 1 }
        decoder = iml_decoder_new({ ctx, pb in
            Unmanaged<App>.fromOpaque(ctx!).takeUnretainedValue().immagine(pb!)
        }, Unmanaged.passUnretained(self).toOpaque())
        guard decoder != nil else { return errore("H.264 decoding is not available.") }
        iml_decoder_set_packet_cb(decoder, { ctx, p, n in
            Unmanaged<App>.fromOpaque(ctx!).takeUnretainedValue().pacchetto(p!, Int(n))
        }, Unmanaged.passUnretained(self).toOpaque())
        // Auto: si parte dal solo cavo, poi la sorgente la mette aggiorna() appena si sa che goggles sono
        if imp.auto { imp.applicaAuto(nil); pannello?.imposta(imp) }
        rx.soloCavo = imp.auto; auto.attivo = imp.auto
        // IM-TAP: dalle impostazioni oppure, nelle prove, con --imtap HOST:PORTA
        if let k = CommandLine.arguments.firstIndex(of: "--imtap") {
            rx.imtapIndirizzo = k + 1 < CommandLine.arguments.count && CommandLine.arguments[k + 1].contains(":") ? CommandLine.arguments[k + 1] : "127.0.0.1:5901"
            rx.imtap = true
        } else if prova == nil && imp.imtap { rx.imtapIndirizzo = indirizzoFlusso(imp); rx.imtap = true }
        if prova != nil && imp.integra { rx.imtapIndirizzo = indirizzoFlusso(imp); rx.imtap = true }
        if let k = CommandLine.arguments.firstIndex(of: "--demo"), k + 1 < CommandLine.arguments.count { rx.demo = URL(fileURLWithPath: CommandLine.arguments[k + 1]) }
        Registratore.bitrate = rx.imtap ? 50_000_000 : 20_000_000
        rx.consuma = { [unowned self] d, salto, t in
            if salto {
                let modo = self.rx.modoDecoder
                iml_decoder_set_hevc(self.decoder, modo)   // liveview DJI H.264, IM-TAP H.265 (libavcodec)
                self.hevcIn = modo == 1
                iml_decoder_reset(self.decoder); self.uscita?.azzera()
            }
            // Prova: --prova-blocco S ferma la decodifica per S secondi, una volta, come un Mac sotto carico.
            if self.prova != nil, self.bloccoDaFare, adesso() - self.primoPezzo > 3, let k = CommandLine.arguments.firstIndex(of: "--prova-blocco"),
               k + 1 < CommandLine.arguments.count, let sec = Double(CommandLine.arguments[k + 1]) { self.bloccoDaFare = false; Thread.sleep(forTimeInterval: sec) }
            if self.primoPezzo == .infinity { self.primoPezzo = adesso() }
            self.schermo.arrivo = t
            iml_decoder_feed(self.decoder, d, Int32(d.count))
        }
        if let i = CommandLine.arguments.firstIndex(of: "--file"), i + 1 < CommandLine.arguments.count {
            let fps = CommandLine.arguments.firstIndex(of: "--fps").flatMap { Double(CommandLine.arguments[$0 + 1]) } ?? 30
            rx.daFile(CommandLine.arguments[i + 1], fps: fps)
        } else { rx.parti() }
        if (prova == nil || CommandLine.arguments.contains("--prova-apertura")) && !NSWorkspace.shared.accessibilityDisplayShouldReduceMotion {
            vista.layoutSubtreeIfNeeded()
            vista.apri()
        }
        aggiorna()
        Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [unowned self] _ in self.aggiorna() }
        if CommandLine.arguments.contains("--registra") { DispatchQueue.main.asyncAfter(deadline: .now() + 1) { [unowned self] in self.registra(nil) } }
        if prova != nil, let k = CommandLine.arguments.firstIndex(of: "--diretta"), k + 1 < CommandLine.arguments.count {
            diretta.audio.provaMic = CommandLine.arguments.contains("--prova-mic")
            diretta.avvia(server: CommandLine.arguments[k + 1], chiave: "prova", kbit: imp.kbit, dim: imp.formato.dimensioni, audio: imp.audio)
        }
        if let (s, cartella) = prova {
            if CommandLine.arguments.contains("--intero") { finestra.toggleFullScreen(nil) }
            if CommandLine.arguments.contains("--pannello") { barra(nil) }
            if let k = CommandLine.arguments.firstIndex(of: "--scheda"), k + 1 < CommandLine.arguments.count { pannello?.scheda(CommandLine.arguments[k + 1]); segnaFianco() }
            if CommandLine.arguments.contains("--senza-osd") { vista.osd = false }
            vista.comandiFissi = true; vista.mostraComandi()
            if let k = CommandLine.arguments.firstIndex(of: "--prova-logo"), k + 1 < CommandLine.arguments.count { pannello?.provaLogo(URL(fileURLWithPath: CommandLine.arguments[k + 1])) }
            if CommandLine.arguments.contains("--prova-colori") { DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [unowned self] in self.pannello?.provaColori(azzera: CommandLine.arguments.contains("--azzera")) } }
            if CommandLine.arguments.contains("--hdmi-prova"), let n = NSScreen.main?.localizedName {
                var i = imp; i.hdmiSchermo = n; i.hdmiUscita = !CommandLine.arguments.contains("--hdmi-grezzo")
                imp = i; lucchettoImp.lock(); impThread = i; lucchettoImp.unlock(); uscita?.aggiorna(i); esterno.usa(n)
            }
            if let k = CommandLine.arguments.firstIndex(of: "--prova-replay"), k + 1 < CommandLine.arguments.count, let dopo = Double(CommandLine.arguments[k + 1]) {
                DispatchQueue.main.asyncAfter(deadline: .now() + dopo) { [unowned self] in self.salvaReplay(nil) }
            }
            if let k = CommandLine.arguments.firstIndex(of: "--prova-clip"), k + 1 < CommandLine.arguments.count, let dopo = Double(CommandLine.arguments[k + 1]) {
                DispatchQueue.main.asyncAfter(deadline: .now() + dopo) { [unowned self] in self.salvaClip(nil) }
            }
            for (k, a) in CommandLine.arguments.enumerated() where a == "--prova-segna" && k + 1 < CommandLine.arguments.count {
                if let dopo = Double(CommandLine.arguments[k + 1]) { DispatchQueue.main.asyncAfter(deadline: .now() + dopo) { [unowned self] in self.segnaMomento(nil) } }
            }
            if let k = CommandLine.arguments.firstIndex(of: "--prova-zoom"), k + 1 < CommandLine.arguments.count, let z = Double(CommandLine.arguments[k + 1]) {
                regia.striscia.provaZoom(z)
            }
            if let k = CommandLine.arguments.firstIndex(of: "--prova-rallenty"), k + 1 < CommandLine.arguments.count, let dopo = Double(CommandLine.arguments[k + 1]) {
                DispatchQueue.main.asyncAfter(deadline: .now() + dopo) { [unowned self] in self.rallenta(nil) }
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + s) { [unowned self] in self.fineProva(cartella) }
        }
    }

    // MARK: video (thread di decodifica e dell'uscita)

    /// Ogni fotogramma intero prima della decodifica (thread di decodifica): al file originale di IM-TAP.
    func pacchetto(_ p: UnsafePointer<UInt8>, _ n: Int) {
        if regNativo.pacchetto(p, n, hevc: hevcIn, schermo.arrivo) { lucchettoImp.lock(); nascondiFino = 0; lucchettoImp.unlock() }
    }

    private var bloccoDaFare = true, primoPezzo = Double.infinity   // solo prove, thread di decodifica
    private var recupero = 0       // solo thread di decodifica
    func immagine(_ pb: CVPixelBuffer) {
        lucchettoImp.lock(); let i = impThread; let nascondi = nascondiFino > adesso() || rx.daNascondere; lucchettoImp.unlock()
        let t = schermo.arrivo
        Cadenza.segna(adesso())
        if nascondi { return }       // immagine grigia del tap e quelle costruite sopra: non si mostrano
        schermo.conta(pb)
        // Integra: il flusso non ha fotogrammi chiave, quindi si decodifica tutto e non si può saltare. Se il Mac resta
        // indietro (21 dic 2026: 3,7 s a 100 fps durante una compilazione) si mostra un'immagine su quattro finché non
        // recupera: la CPU va alla decodifica. Vale anche per IM-TAP sui G3: buttare la coda
        // sporca l'immagine (maxAttesaTap nel Ricevitore). Mentre si registra o si va in diretta si tengono tutte.
        if (rx.maiSaltare || rx.imtap) && adesso() - t > 0.15 && !regOriginale.attiva && !regUscita.attiva && !diretta.attiva {
            recupero += 1
            if recupero % 4 != 0 { return }
        }
        let lento = fermoSulReplay
        lucchettoImp.lock(); let inR = regiaThread; lucchettoImp.unlock()
        if inR { regia.raw.schermo.mostra(pb) }
        else if !lento && (!i.mostraUscita || uscita == nil) { schermo.mostra(pb) }
        let hdmi = !i.hdmiSchermo.isEmpty
        if !lento && hdmi && (!i.hdmiUscita || uscita == nil) { esterno.schermo.mostra(pb) }
        regOriginale.aggiungi(pb, t)
        nImmagini += 1
        if nImmagini == 120, CommandLine.arguments.contains("--calibra") { uscita?.calibra(pb) }
        let obs = syphon.map { iml_syphon_clienti($0) > 0 } ?? false
        if obs || i.replay || lento || inR || i.mostraUscita || (hdmi && i.hdmiUscita) || regUscita.attiva || diretta.attiva || CommandLine.arguments.contains("--uscita") {
            uscita?.nuova(pb, t)
        }
    }

    func uscitaPronta(_ pb: CVPixelBuffer, _ t: Double) {
        lucchettoImp.lock(); let i = impThread; lucchettoImp.unlock()
        if i.replay {                               // la memoria del replay resta sempre dal vivo
            if !Prova.senzaCodaReplay { replay.aggiungi(pb, t) }
            if !Prova.senzaMiniature { miniature.aggiungi(pb, adesso()) }
        }
        if fermoSulReplay { return }
        lucchettoImp.lock(); let inR = regiaThread; lucchettoImp.unlock()
        if inR { regia.uscita.schermo.mostra(pb) } else if i.mostraUscita { schermo.mostra(pb) }
        if !i.hdmiSchermo.isEmpty && i.hdmiUscita { esterno.schermo.mostra(pb) }
        if let s = syphon { iml_syphon_pubblica(s, pb) }
        regUscita.aggiungi(pb, t)
        diretta.aggiungi(pb)
        condivisione.aggiungi(pb)
        if prova != nil { ultimaUscita = pb; if CommandLine.arguments.contains("--misura") { misuraMoto(pb) } }
    }

    /// Prova: quanto si muove l'uscita tra un fotogramma e l'altro (scarto dal movimento lento).
    private func misuraMoto(_ pb: CVPixelBuffer) {
        defer { uscitaPrec = pb }
        guard uscitaPrec != nil, CVPixelBufferGetWidth(pb) >= 1440, let m = Uscita.moto(pb, stimatoreProva, passo: 4) else { return }
        // "tremolio" = variazione del movimento da un fotogramma al successivo
        let d = m - ultimoMoto
        ultimoMoto = m
        motoUscita.append(hypot(d.x, d.y))
    }

    /// Prove da riga di comando: impostazioni di fabbrica più --stab N --intensita X --fisheye --campo G
    /// --zoom X --formato N --inquadra X --logo --registra-cosa N (non vengono salvate).
    func impostazioniDiProva() -> Impostazioni {
        var i = Impostazioni(); i.auto = false
        let a = CommandLine.arguments
        func val(_ k: String) -> Double? { a.firstIndex(of: k).flatMap { $0 + 1 < a.count ? Double(a[$0 + 1]) : nil } }
        if let v = val("--stab") { i.stabilizzazione = Stabilizzazione(rawValue: Int(v)) ?? .spenta }
        if let v = val("--intensita") { i.intensita = v }
        if a.contains("--fisheye") { i.fisheye = true }
        if let v = val("--campo") { i.campoLente = v }
        if let v = val("--zoom") { i.zoom = v }
        if let v = val("--formato") { i.formato = Formato(rawValue: Int(v)) ?? .f4x3 }
        if let v = val("--inquadra") { i.inquadratura = v }
        if a.contains("--logo") { i.logo = true }
        if let v = val("--registra-cosa") { i.registra = CosaRegistrare(rawValue: Int(v)) ?? .uscita }
        if let k = a.firstIndex(of: "--lut"), k + 1 < a.count { i.lut = a[k + 1] }
        if let k = a.firstIndex(of: "--logo-file"), k + 1 < a.count { i.logoFile = a[k + 1]; i.logoNome = (a[k + 1] as NSString).lastPathComponent; i.logoMio = true; i.logo = true }
        if let v = val("--logo-dim") { i.logoDim = v }
        if a.contains("--senza-replay") { i.replay = false }
        if a.contains("--integra") { i.imtap = true; i.integra = true }
        if let k = a.firstIndex(of: "--musica"), k + 1 < a.count { i.audio.musica = a[k + 1]; i.audio.musicaVol = 1 }
        if let v = val("--kbit") { i.kbit = Int(v) }
        if let v = val("--lut-forza") { i.lutForza = v }
        if let v = val("--luminosita") { i.luminosita = v }
        if let v = val("--contrasto") { i.contrasto = v }
        if let v = val("--saturazione") { i.saturazione = v }
        i.mostraUscita = a.contains("--mostra-uscita")
        return i
    }

    func cambiaImpostazioni(_ n: Impostazioni) {
        let prima = imp
        imp = n
        if prova == nil { imp.salva() }
        lucchettoImp.lock(); impThread = n; lucchettoImp.unlock()
        uscita?.aggiorna(n)
        rx.soloCavo = n.auto; auto.attivo = n.auto
        if n.auto != prima.auto || n.imtap != prima.imtap || n.integra != prima.integra { mostraDiagnostica() }
        if indirizzoFlusso(n) != indirizzoFlusso(prima) { rx.imtapIndirizzo = indirizzoFlusso(n) }
        if n.integra && rx.imtapIndirizzo != indirizzoFlusso(n) { rx.imtapIndirizzo = indirizzoFlusso(n) }   // tasto Disconnect goggles
        if n.imtap != prima.imtap && rx.demo == nil { rx.imtap = n.imtap; Registratore.bitrate = n.imtap ? 50_000_000 : 20_000_000 }
        if n.audio != prima.audio { diretta.audioCambiato(n.audio) }
        if !n.replay && prima.replay {
            replay.svuota(); miniature.svuota()
        }
        if n.hdmiSchermo != prima.hdmiSchermo { esterno.usa(n.hdmiSchermo) }
        if n.hdmiUscita != prima.hdmiUscita { esterno.schermo.strato.flush() }
        if prima.mostraUscita && !n.mostraUscita { vista.avviso("Window: raw video") }
        if !prima.mostraUscita && n.mostraUscita { vista.avviso("Window: output (OBS)") }
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ s: NSApplication) -> Bool { true }

    func errore(_ t: String) {
        let a = NSAlert(); a.messageText = t; a.runModal(); NSApp.terminate(nil)
    }

    func aggiorna() {
        let s = rx.statistiche, ora = adesso(), im = schermo.immagini
        let dt = max(ora - prima.t, 0.001)
        let mbit = Double(s.byte - prima.byte) * 8 / dt / 1e6
        let fps = Double(im - prima.immagini) / dt
        prima = (ora, s.byte, im)
        let video = s.stato == .video
        auto.tapVideo = video && rx.imtap
        // Auto: segue i goggles sul cavo, ma non cambia sorgente a metà di una registrazione o di una diretta
        if imp.auto, rx.demo == nil, let scelta = auto.scelta, !(video && (diretta.attiva || tutti.contains { $0.attiva })) {
            var n = imp; n.applicaAuto(scelta)
            if n.imtap != imp.imtap || n.integra != imp.integra {
                FileHandle.standardError.write("AUTO: \(scelta)\n".data(using: .utf8)!)
                cambiaImpostazioni(n); pannello?.imposta(n)
            }
        }
        // IM-TAP: arrivano dati ma nessuna immagine per più di 4 s (19 dic 2026: la O4 passata da 1080p100 H.265
        // a 4K H.264 a metà collegamento; il decoder restava su H.265). Ci si ricollega: il codec si riconosce di nuovo.
        if rx.imtap && rx.demo == nil && mbit > 1 && fps < 0.5 { senzaImmagini += dt } else { senzaImmagini = 0 }
        // Più dei 2 s che il decoder aspetta per un'immagine pulita (attesaChiave), altrimenti ci si ricollega proprio
        // quando sta per partire. E non più spesso di così: sui G3 ricollegarsi disturba gli occhiali (riceviImtap).
        if senzaImmagini > 4 && ora - ricollegato > 15 {
            ricollegato = ora; senzaImmagini = 0; rx.ricollega()
            FileHandle.standardError.write("IM-TAP: dati senza immagini da 4 s, ricollego\n".data(using: .utf8)!)
        }
        // IM-TAP: il file originale aspetta un fotogramma chiave; nel flusso del drone ne arrivano
        // quasi mai, ma il tap ne manda uno a ogni nuova connessione.
        // Spento (17 dic 2026): i fotogrammi chiave arrivano da soli (H.265 ~0,6 s, H.264 ~1,3 s);
        // ricollegarsi ridava solo il grigio del tap e la pixelatura.
        if false && rx.imtap && regNativo.aspettaChiave && Cadenza.fpsNoto != nil && ora - regNativo.avviata > 1.5 && ora - ricollegato > 8 {
            ricollegato = ora
            lucchettoImp.lock(); nascondiFino = ora + 4; lucchettoImp.unlock()
            rx.ricollega()
        }
        // Goggles collegati ma niente video (drone spento o appena staccato): come su Windows niente animazione;
        // se un'immagine c'è già stata resta lì ferma, scurita, con PAUSED.
        var collegati = s.stato == .attesa || s.stato == .muto
        if imp.integra && s.via == .imtap { collegati = false }     // niente PAUSED: la schermata dice quando accendere la O4
        // Goggles staccati e riattaccati (o cambiati): l'immagine ferma è di prima, si torna alla schermata col semaforo
        if s.stato == .senzaRete { riagganciati = true } else if video && fps > 0.5 { riagganciati = false }
        let cavo = SorgenteAuto.cavoRecente(), sulCavo = cavo != SorgenteAuto.Cavo()
        var luce = filtroLuce.passo(Luce.scegli(s, integra: imp.integra, scollegata: SorgenteIntegra.scollegata, sulCavo: sulCavo, tapInArrivo: imp.auto && auto.tapInArrivo),
                                    sulCavo: sulCavo, video: video, ora: ora)
        if let k = CommandLine.arguments.firstIndex(of: "--prova-luce"), k + 1 < CommandLine.arguments.count {
            luce = [.rosso(Luce.staccati), .giallo(Luce.aspetta), .verde(Luce.accendi)][(Int(CommandLine.arguments[k + 1]) ?? 0) % 3]
        }
        vista.semaforo.luce = luce
        let pausa = collegati && !riagganciati && schermo.misura != nil && !CommandLine.arguments.contains("--prova-intro")
        vista.attesa.isHidden = video || pausa
        diagnostica.videoImtap = video && s.via == .imtap   // video IM-TAP/Integra in arrivo (via imtap): IM-TAP c'è di sicuro
        vista.velo.isHidden = !pausa; vista.cartelloPausa.isHidden = !pausa
        if video || pausa { vista.apertura?.fine() }        // col video già pronto l'apertura si interrompe
        vista.scena.accesa = !video && !collegati && vista.apertura == nil
        // il nome resta anche mentre i goggles spariscono dal cavo per un attimo
        if let m = cavo.modello { ultimoModello = (m, ora) }
        var modello = ultimoModello.flatMap { ora - $0.visto < FiltroLuce.perStaccati ? $0.nome : nil }
        if let k = CommandLine.arguments.firstIndex(of: "--prova-modello"), k + 1 < CommandLine.arguments.count { modello = CommandLine.arguments[k + 1] }
        vista.scena.modello = modello
        // goggles sul cavo: si disegna il cavo anche prima che rispondano, non più il Wi-Fi a turno
        vista.scena.modo = modello != nil && (imp.auto || s.via != .wifi) ? .cavo : CommandLine.arguments.contains("--prova-intro") ? .cerca : s.stato == .senzaRete ? .cerca : s.via == .wifi ? .wifi : .cavo
        vista.schermo.strato.isHidden = !(video || pausa)
        var colore: NSColor, testo: String
        voceGoggles?.isHidden = rx.demo == nil
        switch s.stato {
        case .senzaRete where s.via == .demo:
            (colore, testo) = (.systemRed, "DEMO: can't play the file")
            vista.spiega("This video can't be played", s.erroreUsb + "\n\nChoose another DVR video (MP4, H.264 or H.265) from the IM-LINK menu, or go back to the goggles.")
        case .senzaRete where s.via == .imtap && imp.integra && SorgenteIntegra.scollegata:
            let ok = s.erroreUsb == SorgenteIntegra.sicura
            (colore, testo) = (giallo, ok ? "INTEGRA: disconnected" : "INTEGRA: disconnecting")
            vista.spiega(ok ? "You can unplug the goggles now" : "Disconnecting the goggles…",
                         ok ? "The Integra is back to normal. To use it here again, press Connect goggles in the panel (Source)." : "Keep the cable plugged in.\n\n" + s.erroreUsb)
        case .senzaRete where s.via == .imtap && imp.integra:
            (colore, testo) = (.systemRed, "INTEGRA: no stream")
            vista.spiega("Waiting for the Integra video",
                         "Plug the Integra (with IM-TAP) into the Mac with the USB-C cable and link the drone: IM-LINK turns on the goggles' video dump and reads it through adb. "
                         + "To go back to the normal DJI video choose Video source › G3 · DJI liveview in the panel." + (s.erroreUsb.isEmpty ? "" : "\n\n" + s.erroreUsb))
        case .senzaRete where s.via == .imtap:
            (colore, testo) = (.systemRed, "IM-TAP: no stream")
            vista.spiega("Waiting for the IM-TAP stream",
                         "IM-TAP must be running on the goggles. On the USB-C cable keep the address 127.0.0.1:5901: the app runs adb forward by itself. "
                         + "On the goggles' Wi-Fi use 192.168.2.1:5901. To go back to the normal DJI video choose Video source › DJI liveview in the panel."
                         + (s.erroreUsb.isEmpty ? "" : "\n\n" + s.erroreUsb))
        case .senzaRete where AdbIntegra.collegatiRecenti().n3:
            // Gli N3 non hanno la liveview DJI: niente Share Liveview, e la porta 9003 sul cavo non risponde (sessione N3, 22 dic 2026)
            (colore, testo) = (.systemRed, "N3: no DJI liveview")
            vista.spiega("Goggles N3 have no DJI liveview: use IM-TAP",
                         "The Goggles N3 don't have Share Liveview, and their USB-C cable gives no DJI video. With IM-TAP installed on the N3, "
                         + "choose Video source › G3 / N3 · IM-TAP in the panel and keep the address 127.0.0.1:5901."
                         + (s.erroreUsb.isEmpty ? "" : "\n\nUSB: " + s.erroreUsb))
        case .senzaRete where imp.auto:
            (colore, testo) = (.systemRed, "Goggles not connected")
            vista.spiega("Plug in the goggles with a USB-C data cable",
                         "On the Goggles 3 turn on Settings › About › OTG Wired Connection to Computer and Share Liveview: the video starts by itself. "
                         + "For Wi-Fi choose Video source › G3 · DJI liveview in the panel."
                         + (s.erroreUsb.isEmpty ? "" : "\n\nUSB: " + s.erroreUsb))
        case .senzaRete:
            (colore, testo) = (.systemRed, "Goggles not connected")
            vista.spiega("Connect the goggles: Wi-Fi or USB-C cable",
                         "Turn on Share Liveview on the goggles, then choose the DJI\u{2011}GOGGLES3\u{2011}… network from the Mac's Wi-Fi menu. "
                         + "Or plug in a USB-C data cable and turn on Settings › About › OTG Wired Connection to Computer. The video starts by itself."
                         + (s.erroreUsb.isEmpty ? "" : "\n\nUSB: " + s.erroreUsb))
        case .attesa where s.via == .imtap && imp.integra:
            // l'O4 va accesa per ultima: i goggles creano il dump al link solo se il flag c'è già
            if s.erroreUsb.contains("fast USB connected") {
                (colore, testo) = (giallo, "INTEGRA: ready, turn on the O4")
                vista.spiega("Ready: turn on the O4",
                             "The Integra is connected on the fast USB. If the O4 is already on, turn it off, wait 5 seconds and turn it on again.")
            } else {
                (colore, testo) = (giallo, "INTEGRA: getting ready")
                vista.spiega("Getting the Integra ready…",
                             "Keep the O4 off for now: it takes about 20 seconds." + (s.erroreUsb.isEmpty ? "" : "\n\n" + s.erroreUsb))
            }
        case .attesa:
            (colore, testo) = (giallo, "Waiting for video")
            vista.spiega("Waiting for video from the goggles…",
                         s.via == .imtap ? "The video starts by itself a few seconds after the O4 links."
                         : "Make sure the drone is on and DJI Fly is closed on your phone. If macOS asks for access to the local network, choose Allow.")
        case .muto:
            (colore, testo) = (giallo, "Goggles answer, but no video")
            vista.spiega("The goggles answer but send no video",
                         "Turn on the drone. If it is already on, turn Share Liveview off and on again on the goggles" + (s.via == .usb ? "." : ", then reconnect the Wi-Fi."))
        case .video:
            let tot = s.persi + s.ricevuti
            let perc = tot > 0 ? Double(s.persi) * 100 / Double(tot) : 0
            colore = .systemGreen
            testo = String(format: (s.via == .usb ? "USB" : s.via == .imtap ? nomeFonte + " " + s.codec : s.via == .demo ? "DEMO " + s.codec : "Wi-Fi") + "   %.1f Mbit/s   %.0f fps   lost %d (%.2f%%)", locale: Locale(identifier: "en_US"),
                           mbit, fps, s.persi, perc)
                + (syphon.map { iml_syphon_clienti($0) > 0 } == true ? "   OBS ●" : "")
                + (imp.stabilizzazione != .spenta ? "   stab" : "")
        }
        // Il testo segue la luce filtrata: niente "Plug in the goggles" mentre i goggles si stanno solo ricollegando
        switch luce {
        case .giallo(Luce.riprende):
            (colore, testo) = (giallo, "Reconnecting")
            vista.spiega("Reconnecting to the goggles…", "The video comes back by itself in a few seconds.")
        case .giallo(Luce.aspetta) where !imp.integra:
            (colore, testo) = (giallo, "Getting ready")
            vista.spiega("Getting the goggles ready…", "The light turns green when it's time to turn on the O4."
                         + (cavo.g3 && !cavo.n3 && !imp.imtap && !auto.tapInArrivo ? " On stock Goggles 3 turn on Settings › About › OTG Wired Connection to Computer and Share Liveview." : ""))
        case .verde(Luce.accendi) where !imp.integra:
            (colore, testo) = (giallo, "Ready")
            vista.spiega("Waiting for video", "The video starts by itself a few seconds after the O4 links."
                         + (!imp.imtap ? " On stock Goggles 3 make sure Share Liveview is on (and OTG Wired Connection to Computer, if you use the USB-C cable)." : ""))
        default: break
        }
        vista.barraSulVideo(video)
        vista.pallino.layer?.backgroundColor = colore.cgColor
        vista.dati.stringValue = testo
        vista.barra.isHidden = true            // sostituita dall'OSD
        vista.rec.isHidden = true
        let reg: Registrazione = tutti.first(where: \.attiva) ?? regUscita
        let dir = diretta.stato
        osd(s, mbit: mbit, fps: fps, video: video, colore: colore, reg: reg, dir: dir, ora: ora)
        pannello?.diretta(dir)
        pannello?.registrazione(reg.attiva ? Int(ora - reg.avviata) : nil)
        var d = DatiLink()
        d.colore = colore; d.video = video
        d.stato = [.senzaRete: "Not connected", .attesa: "Waiting for video", .muto: "No video", .video: "Connected"][s.stato] ?? ""
        if s.stato != .senzaRete { d.stato += s.via == .usb ? " · USB cable" : s.via == .imtap ? " · " + nomeFonte + " " + s.codec : s.via == .demo ? " · DEMO video" : " · Wi-Fi" }
        d.mbit = mbit; d.fps = fps; d.ricevuti = s.ricevuti; d.persi = s.persi; d.salti = s.salti
        d.ritardoMs = schermo.ritardoRecente * 1000
        d.obs = syphon.map { iml_syphon_clienti($0) > 0 } ?? false
        d.replaySec = imp.replay ? replay.durata : 0
        d.stabMs = uscita?.msAnalisi ?? 0
        d.diretta = dir.inOnda ? String(format: "%.1f Mb/s", dir.mbit) : dir.attiva ? "…" : "off"
        pannello?.dati(d)
        if condivisione.acceso { mostraCondivisione() }   // l'indirizzo cambia se il Mac cambia rete
        if prova != nil || CommandLine.arguments.contains("--registro") { FileHandle.standardError.write((Date().formatted(date: .omitted, time: .standard) + "  \(testo)   coda max \(Int(rx.prendiMaxRitardo() * 1000)) ms   salti \(s.salti)   coda USB piena \(rx.scartiUsb)\n").data(using: .utf8)!) }
    }

    // MARK: OSD e barra comandi

    private func osd(_ s: Statistiche, mbit mbitOSD: Double, fps fpsOSD: Double, video: Bool, colore: NSColor, reg: Registrazione, dir: Diretta.Stato, ora: Double) {
        let grigio = NSColor(white: 0.78, alpha: 1)
        let en = Locale(identifier: "en_US")
        let fonte = s.via == .imtap ? etichettaFonte : "G3 · DJI"    // goggles · sorgente (Ivan, 20 dic 2026)
        let filo = s.via == .usb ? "USB-C" : s.via == .wifi ? "WI-FI" : rx.imtapIndirizzo.hasPrefix("127.") || rx.imtapIndirizzo.hasPrefix("halo") || rx.imtapIndirizzo.hasPrefix("integra") ? "USB-C" : "WI-FI"
        var as1: [(String, NSColor)]
        switch s.stato {
        case .senzaRete: as1 = vista.semaforo.luce == .giallo(Luce.aspetta) || vista.semaforo.luce == .giallo(Luce.riprende) || vista.semaforo.luce == .verde(Luce.accendi) ? [("● CONNECTING", giallo)] : [("● NO LINK", .systemRed)]
        case .attesa: as1 = [("● LINK " + fonte + " " + filo + "  WAITING", giallo)]
        case .muto: as1 = [("● LINK " + fonte + " " + filo + "  NO VIDEO", giallo)]
        case .video:
            as1 = [(s.via == .demo ? "● DEMO · " + (rx.demo?.lastPathComponent ?? "") : "● LINK " + fonte + " " + filo, .white)]
            let codec = (s.via == .imtap || s.via == .demo) && !s.codec.isEmpty ? s.codec : "H.264"
            as1.append((codec + (schermo.misura.map { " \($0.0)×\($0.1)" } ?? ""), grigio))
            if imp.integra { let o = AvvisoIntegra.impostazioneO4(fpsOSD); if !o.isEmpty { as1.append((o, grigio)) } }
            if imp.integra { let a = AvvisoIntegra.testo; if !a.isEmpty { as1.append(("⚠ " + a, giallo)) } }
        }
        // il pallino prende il colore dello stato, il resto della riga resta bianco
        let a = NSMutableAttributedString(attributedString: Vista.righe(as1, destra: false))
        a.addAttribute(.foregroundColor, value: colore, range: NSRange(location: 0, length: 1))
        vista.osdAS.attributedStringValue = a

        var ad: [(String, NSColor)] = []
        if reg.attiva { let t = Int(ora - reg.avviata); ad.append((String(format: "● REC %02d:%02d", t / 60, t % 60), .systemRed)) }
        if dir.inOnda { ad.append((String(format: "● LIVE %02d:%02d  %.1f Mb/s", locale: en, dir.secondi / 60, dir.secondi % 60, dir.mbit), .systemOrange)) }
        else if dir.attiva { ad.append(("LIVE …", .systemOrange)) }
        if imp.replay, video { ad.append((String(format: "REPLAY %.0fs", replay.durata) + (replay.durata >= 29 ? " READY" : ""), grigio)) }
        if rallenty.attivo { ad.append(("SLOW-MO", giallo)) }
        vista.osdAD.attributedStringValue = Vista.righe(ad, destra: true)

        if video {
            let tot = s.persi + s.ricevuti
            let perc = tot > 0 ? Double(s.persi) * 100 / Double(tot) : 0
            vista.osdBS.attributedStringValue = Vista.righe([(String(format: "%.1f Mb/s", locale: en, mbitOSD), .white),
                (String(format: "%.0f FPS  LOST %.2f%%", locale: en, fpsOSD, perc), perc > 1 ? .systemOrange : grigio)], destra: false)
            var bd: [(String, NSColor)] = []
            if syphon.map({ iml_syphon_clienti($0) > 0 }) == true { bd.append(("OBS ●", .white)) }
            bd.append((String(format: "DELAY %.0f ms", schermo.ritardoRecente * 1000), bd.isEmpty ? .white : grigio))
            bd.append(("STAB " + ["OFF", "INSTANT", "SMOOTH"][min(2, imp.stabilizzazione.rawValue)], grigio))
            vista.osdBD.attributedStringValue = Vista.righe(bd, destra: true)
        } else {
            vista.osdBS.stringValue = ""; vista.osdBD.stringValue = ""
        }
        aggiornaRegia(s, mbit: mbitOSD, fps: fpsOSD, video: video, colore: colore, reg: reg, dir: dir, ora: ora, as1: as1)
        // barra comandi
        bRegia.isHidden = modiFinestra != 0
        bRec.testo = reg.attiva ? "■ Stop" : "● Rec"; bRec.colore = reg.attiva ? .systemRed : .white
        bLive.testo = dir.attiva ? "■ End live" : "Live"; bLive.colore = dir.attiva ? .systemOrange : .white
        bVista.testo = imp.mostraUscita ? "Output" : "Raw"
        bPannello.colore = pannelloVisibile ? giallo : .white
        segnaFianco()
        fianco.acceso(Pannello.kRecord, reg.attiva ? .systemRed : nil)
        fianco.acceso(Pannello.kLive, dir.attiva ? .systemOrange : nil)
        fianco.acceso(Pannello.kPhones, condivisione.acceso ? .systemGreen : nil)
        for b in [bReplay!, bLento!] { b.isEnabled = imp.replay; b.alphaValue = imp.replay ? 1 : 0.4 }
    }

    private func creaComandi() {
        bRec = BottoneOSD("● Rec", "R", aiuto: "Start/stop recording") { [unowned self] in self.registra(nil) }
        bReplay = BottoneOSD("Replay", "S", aiuto: "Save the last seconds (10, 20, 30 or 60: pick it on the Regia strip)") { [unowned self] in self.salvaReplay(nil) }
        bLento = BottoneOSD("Slow-mo", "M", aiuto: "Slow-motion replay of the last seconds (length: left edge of the yellow box in the Control Room). Press again to go back to live.") { [unowned self] in self.rallenta(nil) }
        bLive = BottoneOSD("Live", "L", aiuto: "Go live / end live (set it up in the Live tab)") { [unowned self] in self.vaiInDiretta() }
        bVista = BottoneOSD("Raw", "U", aiuto: "What the window shows. Fly with Raw: it has the lowest delay. Output is what OBS, recording and replay get.") { [unowned self] in self.mostraUscita(nil) }
        bPannello = BottoneOSD("⚙︎", "Tab", aiuto: "Settings") { [unowned self] in self.barra(nil) }
        for b in [bRec!, bReplay!, bLento!] { vista.aggiungiComando(b) }
        vista.separaComandi()
        bRegia = BottoneOSD("Regia", "W", aiuto: "Switch to Regia: Raw and Output side by side, replay strip, big buttons") { [unowned self] in self.cambiaVista(nil) }
        vista.aggiungiComando(bLive); vista.aggiungiComando(bVista); vista.aggiungiComando(bRegia)
        vista.separaComandi()
        vista.aggiungiComando(bPannello)
        vista.tastoD = { [unowned self] in self.barra(nil) }
        tRec = TastoRegia("● REC", "R", aiuto: "Start/stop recording") { [unowned self] in self.registra(nil) }
        tReplay = TastoRegia("REPLAY", "S", aiuto: "Save the last 10, 20, 30 or 60 seconds: pick it with the buttons on the strip. Shift+S (or SAVE CLIP on the strip) saves only the yellow box, at normal speed.") { [unowned self] in self.salvaReplay(nil) }
        tLento = TastoRegia("SLOW-MO", "M", aiuto: "Slow-motion replay of the last seconds. Drag the yellow box on the strip above to choose the start point, then press SLOW-MO; drag its left edge to change the length.") { [unowned self] in self.rallenta(nil) }
        tLive = TastoRegia("LIVE", "L", aiuto: "Go live / end live (set it up in the Live tab)") { [unowned self] in self.vaiInDiretta() }
        for x in [tRec!, tReplay!, tLento!, tLive!] { regia.aggiungi(x) }
        regia.striscia.azione = { [unowned self] fa in self.rallentaDa(fa) }
        regia.striscia.sceltaFattore = { f in Rallenty.quattro = f >= 4 }
        regia.striscia.salvaClip = { [unowned self] in self.salvaClip(nil) }
        vista.mostraComandi()
    }

    private func aggiornaRegia(_ s: Statistiche, mbit: Double, fps: Double, video: Bool, colore: NSColor, reg: Registrazione, dir: Diretta.Stato, ora: Double, as1: [(String, NSColor)]) {
        let su = inRegia && video
        if regia.isHidden == su { regia.isHidden = !su }
        lucchettoImp.lock(); regiaThread = su; lucchettoImp.unlock()
        guard su else { return }
        let en = Locale(identifier: "en_US"), grigio = NSColor(white: 0.78, alpha: 1)
        let a = NSMutableAttributedString(attributedString: Vista.righe(as1, destra: false))
        a.addAttribute(.foregroundColor, value: colore, range: NSRange(location: 0, length: 1))
        regia.raw.alto.attributedStringValue = a
        let tot = s.persi + s.ricevuti
        let perc = tot > 0 ? Double(s.persi) * 100 / Double(tot) : 0
        regia.raw.basso.attributedStringValue = Vista.righe([(String(format: "%.1f Mb/s", locale: en, mbit), .white),
            (String(format: "%.0f FPS  LOST %.2f%%", locale: en, fps, perc), perc > 1 ? .systemOrange : grigio)], destra: false)
        let lento = rallenty.attivo
        if lento { regia.uscita.segna("SLOW-MO", giallo, .black, bordo: dir.inOnda ? .systemRed : giallo) }
        else if dir.inOnda { regia.uscita.segna("ON AIR", .systemRed, .white, bordo: .systemRed) }
        else if reg.attiva { regia.uscita.segna("REC", .systemRed, .white, bordo: nil) }
        else { regia.uscita.segna("PROGRAM", NSColor(white: 0, alpha: 0.6), NSColor(white: 0.75, alpha: 1), bordo: nil) }
        regia.uscita.nota.stringValue = dir.inOnda ? "live" : "goes to OBS, recording and live"
        regia.striscia.durata = imp.replay ? replay.durata : 0
        regia.striscia.attivo = lento
        if imp.replay { regia.striscia.miniature = miniature.elenco }
        if !lento && !regia.striscia.inMano && !regia.striscia.sceltaManuale { regia.striscia.scelto = regia.striscia.lungo }
        let fpsLento = Double(Cadenza.fps ?? 30)
        regia.striscia.fattori = Rallenty.fattori(fpsLento); regia.striscia.fattore = Rallenty.fattore(fpsLento)
        func tempo(_ t: Int) -> String { String(format: "%02d:%02d", t / 60, t % 60) }
        let cosa = ["Output", "Original", "Both files", "Whole window"][min(3, imp.registra.rawValue)]
        tRec.titolo = reg.attiva ? "■ STOP" : "● REC"; tRec.acceso = reg.attiva ? .systemRed : nil
        tRec.stato = reg.attiva ? "● " + tempo(Int(ora - reg.avviata)) + " · " + cosa : "stopped · " + cosa
        tReplay.abilitato = imp.replay
        tReplay.stato = imp.replay ? String(format: "saves the last %.0f s", min(regia.striscia.vista, replay.durata)) : "off (Record tab)"
        tLento.abilitato = imp.replay; tLento.acceso = lento ? giallo : nil
        tLento.stato = lento ? "▶ playing · M = back to live" : String(format: "last %.0f s · %.0f×", Rallenty.secondi, Rallenty.fattore(Double(Cadenza.fps ?? 30)))
        let serv = Servizio.tutti[min(Servizio.tutti.count - 1, imp.servizio)].nome
        tLive.titolo = dir.attiva ? "■ END LIVE" : "LIVE"; tLive.acceso = dir.attiva ? .systemOrange : nil
        tLive.stato = dir.inOnda ? String(format: "● ON AIR %@ · %.1f Mb/s", locale: en, tempo(dir.secondi), dir.mbit)
            : dir.attiva ? "connecting…" : serv + String(format: " · %g Mbit/s", locale: en, Double(imp.kbit) / 1000)
        let obs = syphon.map { iml_syphon_clienti($0) > 0 } == true
        let filo = s.via == .usb ? "USB-C" : s.via == .wifi ? "Wi-Fi" : s.via == .demo ? "off · demo video" : "IM-TAP"
        regia.stato.stringValue = String(format: "● Goggles %@    Delay %.0f ms    Stab %@    OBS %@    Second screen %@    Tab settings%@", locale: en,
            filo, schermo.ritardoRecente * 1000, ["off", "Instant", "Smooth"][min(2, imp.stabilizzazione.rawValue)],
            obs ? "connected" : "—", imp.hdmiSchermo.isEmpty ? "off" : imp.hdmiSchermo, modiFinestra == 0 ? "    W OSD" : "")
    }

    /// Pannello › Output › Window.
    private func scegliModi(_ k: Int) {
        guard (k == 1) != inRegia else { return }
        cambiaVista(nil)
    }
    /// Tasto W: da OSD a Regia e ritorno (solo se sono accese tutte e due).
    @objc func cambiaVista(_ s: Any?) {
        guard modiFinestra == 0 else { return vista.avviso(modiFinestra == 1 ? "Regia is off: Settings › Output › Window" : "OSD is off: Settings › Output › Window") }
        inRegia.toggle()
        pannello?.modi(inRegia ? 1 : 0)
        if prova == nil { UserDefaults.standard.set(inRegia, forKey: "regia") }
        aggiorna()
        if !inRegia { vista.mostraComandi() }
    }

    @objc func osdSiNo(_ s: Any?) {
        vista.osd.toggle()
        if prova == nil { UserDefaults.standard.set(vista.osd, forKey: "osd") }
    }
    @objc func liveSiNo(_ s: Any?) { vaiInDiretta() }

    // MARK: menu

    /// Schermo intero a pannello chiuso: niente striscia, il video prende tutto (Tab la riporta col pannello).
    func segnaFianco() {
        fianco.segna(pannelloVisibile ? pannello?.aperta : nil)
        larghezzaFianco?.constant = finestra?.styleMask.contains(.fullScreen) == true && !pannelloVisibile ? 0 : Fianco.larghezza
    }
    var pannelloVisibile: Bool { (larghezzaPannello?.constant ?? 0) > 0 }

    /// Tab (o D): apre/chiude il pannello a schede. La finestra resta della stessa misura, il video si restringe.
    @objc func barra(_ s: Any?) {
        let vis = !pannelloVisibile
        larghezzaPannello?.constant = vis ? Pannello.larghezza : 0
        pannello?.vista.isHidden = !vis
        if prova == nil { UserDefaults.standard.set(vis, forKey: "pannelloOSD") }   // le prove non cambiano le tue scelte
        if vis { pannello?.inCima() }
        bPannello?.colore = vis ? giallo : .white
        segnaFianco()
        finestra.makeFirstResponder(vista)
    }

    @objc func registra(_ s: Any?) {
        if tutti.contains(where: \.attiva) {
            regFinestra.ferma()
            for reg in tutti where reg.attiva {
                reg.ferma { [unowned self] u in
                    self.aggiorna()
                    if let u = u { self.vista.avviso("Saved: \(u.lastPathComponent)") }
                }
            }
        } else {
            var regs: [Registrazione] = []
            if imp.registra == .uscita || imp.registra == .entrambi { regs.append(regUscita) }
            if imp.registra == .originale || imp.registra == .entrambi { regs.append(rx.imtap ? regNativo : regOriginale) }
            var avvii = regs.map { r in { r.avvia() } }
            if imp.registra == .finestra { avvii.append { [unowned self] in self.regFinestra.avvia(self.finestra) } }
            for avvia in avvii {
                if let e = avvia() {
                    if prova != nil { print("registrazione non partita: \(e)"); continue }
                    let a = NSAlert(); a.messageText = "Cannot start recording"; a.informativeText = e; a.runModal()
                }
            }
        }
        aggiorna()
    }

    // MARK: diretta

    /// Nome nel Portachiavi per il servizio scelto.
    private var contoChiave: String { Servizio.tutti[imp.servizio].nome }

    func vaiInDiretta() {
        if diretta.attiva {
            let a = NSAlert(); a.messageText = "End the live stream?"
            a.addButton(withTitle: "End live"); a.addButton(withTitle: "Keep streaming")
            if a.runModal() == .alertFirstButtonReturn { diretta.ferma(); DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { self.aggiorna() } }
            return
        }
        let s = Servizio.tutti[imp.servizio]
        var chiave = Portachiavi.leggi(contoChiave) ?? ""
        if chiave.isEmpty || (s.server.isEmpty && imp.serverMio.isEmpty) {
            guard chiediChiave(), let c = Portachiavi.leggi(contoChiave) else { return }
            chiave = c
        }
        let a = NSAlert(); a.messageText = "Go live on \(s.nome)?"
        let micNome = imp.audio.mic.isEmpty ? nil : Audio.microfoni().first { $0.0 == imp.audio.mic }?.1
        let musica = imp.audio.musica.isEmpty ? nil : (imp.audio.musica as NSString).lastPathComponent
        a.informativeText = "Your video will be sent out, with the settings in this panel.\n\nMicrophone: \(micNome ?? "off")\nMusic: \(musica ?? "off")"
        a.addButton(withTitle: "Go live"); a.addButton(withTitle: "Cancel")
        guard a.runModal() == .alertFirstButtonReturn else { return }
        diretta.avvia(server: s.server.isEmpty ? imp.serverMio : s.server, chiave: chiave, kbit: imp.kbit, dim: imp.formato.dimensioni, audio: imp.audio)
        aggiorna()
    }

    /// Chiede la chiave (e il server, se Custom). Vero se è stata salvata.
    func chiediChiave() -> Bool {
        let s = Servizio.tutti[imp.servizio]
        let a = NSAlert(); a.messageText = "\(s.nome): stream key"
        a.informativeText = "Copy it from the live page of \(s.server.isEmpty ? "your service" : s.nome) and paste it here. It is kept in this Mac's Keychain. Never show it to anyone."
        let chiave = NSSecureTextField(frame: NSRect(x: 0, y: 0, width: 320, height: 24)); chiave.placeholderString = "Stream key"
        let server = NSTextField(frame: NSRect(x: 0, y: 32, width: 320, height: 24)); server.placeholderString = "rtmp://server/app"
        server.stringValue = imp.serverMio
        let v = NSView(frame: NSRect(x: 0, y: 0, width: 320, height: s.server.isEmpty ? 56 : 24))
        v.addSubview(chiave); if s.server.isEmpty { v.addSubview(server) }
        a.accessoryView = v
        a.addButton(withTitle: "Save"); a.addButton(withTitle: "Cancel")
        a.window.initialFirstResponder = s.server.isEmpty ? server : chiave
        let lettere = tasti.map(\.keyEquivalent)
        tasti.forEach { $0.keyEquivalent = "" }
        defer { for (m, l) in zip(tasti, lettere) { m.keyEquivalent = l } }
        guard a.runModal() == .alertFirstButtonReturn else { return false }
        let k = chiave.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        if s.server.isEmpty {
            var n = imp; n.serverMio = server.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
            cambiaImpostazioni(n); pannello?.imposta(n)
            if n.serverMio.isEmpty { return false }
        }
        if k.isEmpty { return !(Portachiavi.leggi(contoChiave) ?? "").isEmpty }
        if Portachiavi.scrivi(contoChiave, k) { vista.avviso("Stream key saved"); return true }
        vista.avviso("Stream key not saved")
        return false
    }

    /// Indirizzo del flusso TCP: quello di IM-TAP, oppure quello scritto a mano per un'altra mod (privato).
    private func indirizzoFlusso(_ i: Impostazioni) -> String {
        if i.integra { return SorgenteIntegra.scollegata ? SorgenteIntegra.indirizzoScollegata : SorgenteIntegra.indirizzo }
        return i.auto ? "127.0.0.1:5901" : i.imtapIndirizzo    // Auto: solo cavo, mai un indirizzo Wi-Fi rimasto salvato
    }
    /// Goggles e sorgente per la scritta in alto sul RAW: "G3 · IM-TAP", "INTEGRA · IM-TAP", ...
    private var etichettaFonte: String {
        if imp.integra { return "INTEGRA · IM-TAP" }
        return AdbIntegra.collegatiRecenti().n3 ? "N3 · IM-TAP" : "G3 · IM-TAP"
    }
    /// Nome della sorgente TCP nelle scritte: IM-TAP o TCP.
    private var nomeFonte: String {
        if imp.integra { return SorgenteIntegra.nome }
        return "IM-TAP"
    }

    @objc func salvaReplay(_ s: Any?) {
        guard imp.replay else { return vista.avviso("Replay is off: turn it on in Settings (Cmd+,)") }
        let sec = regia.striscia.vista
        vista.avviso("Saving the last \(Int(min(sec, replay.durata.rounded()))) s…")
        replay.salva(ultimi: sec) { [unowned self] u, e in
            self.vista.avviso(u.map { "Replay saved: \($0.lastPathComponent)" } ?? (e ?? "Replay not saved"))
            if let u = u, self.prova != nil { print("replay: \(u.path)") }
        }
    }

    /// Shift+S o "SAVE CLIP" sulla striscia: salva solo il pezzo del riquadro giallo, a velocità normale.
    @objc func salvaClip(_ s: Any?) {
        guard imp.replay else { return vista.avviso("Replay is off: turn it on in Settings (Cmd+,)") }
        let st = regia.striscia
        vista.avviso(String(format: "Saving the clip: %.0f s…", st.lungo))
        replay.salva(tratto: (st.scelto, st.lungo)) { [unowned self] u, e in
            self.vista.avviso(u.map { "Clip saved: \($0.lastPathComponent)" } ?? (e ?? "Clip not saved"))
            if let u = u, self.prova != nil { print("clip: \(u.path)") }
        }
    }

    /// Prova senza goggles: un video DVR (.mp4) gira in ciclo al posto dei goggles; tutte le funzioni lavorano su quello.
    @objc func provaConDVR(_ s: Any?) {
        let p = NSOpenPanel()
        p.allowedContentTypes = [.mpeg4Movie, .quickTimeMovie]
        p.message = "Choose a DVR video from the goggles (MP4, H.264 or H.265). It plays in a loop as if it came from the goggles."
        p.prompt = "Play as Demo"
        guard p.runModal() == .OK, let u = p.url else { return }
        rx.demo = u
        Registratore.bitrate = 50_000_000
        vista.avviso("DEMO · \(u.lastPathComponent) · IM-LINK menu › Back to Goggles to stop")
    }
    @objc func tornaAiGoggles(_ s: Any?) {
        guard rx.demo != nil else { return }
        rx.demo = nil
        rx.imtap = imp.imtap
        Registratore.bitrate = rx.imtap ? 50_000_000 : 20_000_000
        vista.avviso("Back to the goggles")
    }

    /// Tasto B: segnalino sulla striscia del replay, per ritrovare il momento e mandarlo in slow-mo.
    @objc func segnaMomento(_ s: Any?) {
        guard imp.replay else { return vista.avviso("Markers need Replay: turn it on in Settings (Cmd+,)") }
        regia.striscia.segna()
        vista.avviso("Marked · click the white flag on the replay strip for slow-mo")
    }

    /// Tasto M: replay al rallentatore degli ultimi 10 s su finestra, OBS, diretta e registrazione dell'uscita.
    @objc func rallenta(_ s: Any?) {
        // Se l'utente ha spostato il riquadro sulla striscia, lo slow-mo parte da lì; altrimenti dagli ultimi secondi.
        let st = regia.striscia, da = st.sceltaManuale ? st.scelto : nil
        st.sceltaManuale = false
        rallentaDa(da)
    }

    /// `indietro`: secondi fa in cui parte lo slow-mo (striscia della regia); nil = gli ultimi 10 s.
    func rallentaDa(_ indietro: Double?) {
        guard imp.replay else { return vista.avviso("Slow-mo needs Replay: turn it on in Settings (Cmd+,)") }
        if rallenty.attivo {
            rallenty.ferma()
            // dalla striscia: ferma quello in corso e riparte dal punto nuovo
            if let d = indietro { DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { [unowned self] in self.rallentaDa(d) } }
            return
        }
        let pezzi = indietro.map { replay.tratto(da: $0, lungo: Rallenty.secondi) } ?? replay.ultimi(Rallenty.secondi)
        guard pezzi.count > 10 else { return vista.avviso("Nothing to replay yet") }
        let fps = Double(Cadenza.fps ?? 30)
        let f = Rallenty.fattore(fps)
        vista.avviso(String(format: "SLOW-MO %.0f× (%.0f → %.0f fps)  ·  M = back to live", f, fps, fps / f))
        lucchettoImp.lock(); let i = impThread; lucchettoImp.unlock()
        let inizio = adesso()
        rallenty.avvia(pezzi, fattore: f, mostra: { [unowned self] pb in
            self.lucchettoImp.lock(); let inR = self.regiaThread; self.lucchettoImp.unlock()
            if inR { self.regia.uscita.schermo.mostra(pb) } else { self.schermo.mostra(pb) }
            if !i.hdmiSchermo.isEmpty { self.esterno.schermo.mostra(pb) }
            if let s = self.syphon { iml_syphon_pubblica(s, pb) }
            self.regUscita.aggiungi(pb, adesso())
            self.diretta.aggiungi(pb)
            self.condivisione.aggiungi(pb)
        }, fine: { [unowned self] n in
            let d = adesso() - inizio
            self.vista.avviso("Live")
            if self.prova != nil { print(String(format: "rallentatore: %d immagini in %.1f s (%.1f fps mostrati), fattore %.0f, sorgente %.0f fps", n, d, Double(n) / max(d, 0.001), f, fps)) }
        })
    }





    @objc func mostraUscita(_ s: Any?) {
        var n = imp; n.mostraUscita.toggle()
        cambiaImpostazioni(n)
        pannello?.imposta(imp)
    }

    @objc func impostazioni(_ s: Any?) { if !pannelloVisibile { barra(s) } }

    /// Elenco schermi per l'HDMI: tutti tranne quello dove sta la finestra con gli strumenti.
    @objc func schermiCambiati(_ n: Any?) {
        let mio = finestra.screen?.localizedName
        pannello?.schermi(NSScreen.screens.map(\.localizedName).filter { $0 != mio })
        esterno.usa(imp.hdmiSchermo == mio ? "" : imp.hdmiSchermo)
    }

    /// Buy Me a Coffee di IMFPV (Ivan, 22 dic 2026: gli N3 comprati solo per i test). Solo su richiesta, mai popup.
    static let linkSupporto = URL(string: "https://buymeacoffee.com/imfpv")!
    @objc func supporta(_ s: Any?) { NSWorkspace.shared.open(Self.linkSupporto) }
    @objc func informazioni(_ s: Any?) {
        let t = NSMutableAttributedString(string: "IM-LINK is free, but new goggles to test cost money. If you like it, you can ",
                                          attributes: [.font: NSFont.systemFont(ofSize: 11), .foregroundColor: NSColor.labelColor])
        t.append(NSAttributedString(string: "buy me a coffee ☕", attributes: [.font: NSFont.systemFont(ofSize: 11), .link: Self.linkSupporto]))
        t.append(NSAttributedString(string: ".", attributes: [.font: NSFont.systemFont(ofSize: 11), .foregroundColor: NSColor.labelColor]))
        let c = NSMutableParagraphStyle(); c.alignment = .center
        t.addAttribute(.paragraphStyle, value: c, range: NSRange(location: 0, length: t.length))
        NSApp.orderFrontStandardAboutPanel(options: [.credits: t])
        NSApp.activate(ignoringOtherApps: true)
    }

    @objc func apriCartella(_ s: Any?) {
        try? FileManager.default.createDirectory(at: Registratore.cartella, withIntermediateDirectories: true)
        NSWorkspace.shared.open(Registratore.cartella)
    }

    func applicationShouldTerminate(_ s: NSApplication) -> NSApplication.TerminateReply {
        regFinestra.ferma()
        diretta.ferma()
        let attivi = tutti.filter(\.attiva)
        guard !attivi.isEmpty else { return .terminateNow }
        var restano = attivi.count
        for r in attivi { r.ferma { _ in restano -= 1; if restano == 0 { NSApp.reply(toApplicationShouldTerminate: true) } } }
        return .terminateLater
    }

    func menu() {
        let m = NSMenu()
        let a = NSMenuItem(); m.addItem(a)
        a.submenu = NSMenu()
        let ab = a.submenu!.addItem(withTitle: "About IM-LINK Mac", action: #selector(informazioni(_:)), keyEquivalent: "")
        ab.target = self
        let sp = a.submenu!.addItem(withTitle: "Support IM-LINK ☕…", action: #selector(supporta(_:)), keyEquivalent: "")
        sp.target = self
        a.submenu!.addItem(.separator())
        let im = a.submenu!.addItem(withTitle: "Show Panel", action: #selector(impostazioni(_:)), keyEquivalent: ",")
        im.target = self
        a.submenu!.addItem(.separator())
        let dv = a.submenu!.addItem(withTitle: "Try with a DVR Video…", action: #selector(provaConDVR(_:)), keyEquivalent: "")
        dv.target = self
        let tg = a.submenu!.addItem(withTitle: "Back to Goggles", action: #selector(tornaAiGoggles(_:)), keyEquivalent: "")
        tg.target = self; tg.isHidden = true; voceGoggles = tg
        a.submenu!.addItem(.separator())
        a.submenu!.addItem(withTitle: "Hide IM-LINK Mac", action: #selector(NSApplication.hide(_:)), keyEquivalent: "h")
        a.submenu!.addItem(.separator())
        a.submenu!.addItem(withTitle: "Quit IM-LINK Mac", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        let v = NSMenuItem(); m.addItem(v)
        v.submenu = NSMenu(title: "View")
        let f = v.submenu!.addItem(withTitle: "Full Screen", action: #selector(NSWindow.toggleFullScreen(_:)), keyEquivalent: "f")
        f.keyEquivalentModifierMask = []
        let b = v.submenu!.addItem(withTitle: "Show/Hide Settings", action: #selector(barra(_:)), keyEquivalent: "\t")
        b.keyEquivalentModifierMask = []
        b.target = self
        let o = v.submenu!.addItem(withTitle: "Show/Hide OSD", action: #selector(osdSiNo(_:)), keyEquivalent: "o")
        o.keyEquivalentModifierMask = []
        o.target = self
        let w = v.submenu!.addItem(withTitle: "Switch OSD / Regia", action: #selector(cambiaVista(_:)), keyEquivalent: "w")
        w.keyEquivalentModifierMask = []
        w.target = self
        let u = v.submenu!.addItem(withTitle: "Show Output (OBS) / Raw Video", action: #selector(mostraUscita(_:)), keyEquivalent: "u")
        u.keyEquivalentModifierMask = []
        u.target = self
        // Serve per Cmd+V quando si incolla la chiave della diretta.
        let ed = NSMenuItem(); m.insertItem(ed, at: 1)
        ed.submenu = NSMenu(title: "Edit")
        ed.submenu!.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
        ed.submenu!.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
        ed.submenu!.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        ed.submenu!.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        let rg = NSMenuItem(); m.addItem(rg)
        rg.submenu = NSMenu(title: "Record")
        let r = rg.submenu!.addItem(withTitle: "Start/Stop Recording", action: #selector(registra(_:)), keyEquivalent: "r")
        r.keyEquivalentModifierMask = []
        r.target = self
        let sv = rg.submenu!.addItem(withTitle: "Save Replay (last 10–60 s)", action: #selector(salvaReplay(_:)), keyEquivalent: "s")
        sv.keyEquivalentModifierMask = []
        let sc = rg.submenu!.addItem(withTitle: "Save Clip (yellow box)", action: #selector(salvaClip(_:)), keyEquivalent: "S")
        sc.keyEquivalentModifierMask = [.shift]
        sv.target = self
        let sm = rg.submenu!.addItem(withTitle: "Slow-mo Replay", action: #selector(rallenta(_:)), keyEquivalent: "m")
        sm.keyEquivalentModifierMask = []
        sm.target = self
        let sg = rg.submenu!.addItem(withTitle: "Mark This Moment", action: #selector(segnaMomento(_:)), keyEquivalent: "b")
        sg.keyEquivalentModifierMask = []
        sg.target = self
        let lv = rg.submenu!.addItem(withTitle: "Go Live / End Live", action: #selector(liveSiNo(_:)), keyEquivalent: "l")
        lv.keyEquivalentModifierMask = []
        lv.target = self
        let c = rg.submenu!.addItem(withTitle: "Open Recordings Folder", action: #selector(apriCartella(_:)), keyEquivalent: "")
        c.target = self
        tasti = [f, b, o, w, u, r, sv, sm, lv]
        NSApp.mainMenu = m
    }

    // MARK: prova automatica

    func fineProva(_ cartella: String) {
        let (pb, r) = schermo.perProva()
        let o = r.sorted()
        if !o.isEmpty {
            print(String(format: "immagini %d, dal pacchetto allo schermo: mediana %.1f ms, 95%% %.1f ms, max %.1f ms",
                         o.count, o[o.count / 2] * 1000, o[o.count * 95 / 100] * 1000, o.last! * 1000))
        }
        func salva(_ rep: NSBitmapImageRep, _ nome: String) {
            try? rep.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: cartella + "/" + nome))
        }
        if let pb = pb, let cg = CIContext().createCGImage(CIImage(cvPixelBuffer: pb), from: CGRect(x: 0, y: 0, width: CVPixelBufferGetWidth(pb), height: CVPixelBufferGetHeight(pb))) {
            salva(NSBitmapImageRep(cgImage: cg), "video.png")
        }
        if let pb = ultimaUscita, let cg = CIContext().createCGImage(CIImage(cvPixelBuffer: pb), from: CGRect(x: 0, y: 0, width: CVPixelBufferGetWidth(pb), height: CVPixelBufferGetHeight(pb))) {
            salva(NSBitmapImageRep(cgImage: cg), "uscita.png")
        }
        // La finestra com'è davvero sullo schermo, video compreso (per le proprie finestre non serve permesso).
        if let cg = CGWindowListCreateImage(.null, .optionIncludingWindow, CGWindowID(finestra.windowNumber), .boundsIgnoreFraming) {
            salva(NSBitmapImageRep(cgImage: cg), "finestra.png")
        }
        if let n = esterno.numeroFinestra, let cg = CGWindowListCreateImage(.null, .optionIncludingWindow, CGWindowID(n), .boundsIgnoreFraming) {
            salva(NSBitmapImageRep(cgImage: cg), "hdmi.png")
        }
        print("stato dello strato video: \(schermo.strato.status.rawValue) (1 = in riproduzione)")
        if let u = uscita { print(String(format: "analisi movimento: %.1f ms per immagine", u.msAnalisi)) }
        let mu = motoUscita.sorted()
        if !mu.isEmpty { print(String(format: "tremolio uscita: mediana %.4f, 90%% %.4f (unità: mezza altezza)", mu[mu.count / 2], mu[mu.count * 9 / 10])) }
        if CommandLine.arguments.contains("--salva-replay") {
            replay.salva { u, e in print("replay: \(u?.path ?? e ?? "?")"); self.chiudiProva() }
        } else { chiudiProva() }
    }

    func chiudiProva() {
        regFinestra.ferma()
        let attivi = tutti.filter(\.attiva)
        if attivi.isEmpty { exit(0) }
        var restano = attivi.count
        for r in attivi {
            r.ferma { u in
                if let u = u { print("registrazione: \(u.path)  scartate \(r.scartate)") }
                restano -= 1; if restano == 0 { exit(0) }
            }
        }
    }
}

var ip = "192.168.2.1", porta: UInt16 = 9003
var prova: (Double, String)?
let arg = CommandLine.arguments
if let i = arg.firstIndex(of: "--goggles"), i + 1 < arg.count {
    let p = arg[i + 1].split(separator: ":")
    ip = String(p[0])
    if p.count > 1, let n = UInt16(p[1]) { porta = n }
}
if let i = arg.firstIndex(of: "--prova"), i + 2 < arg.count { prova = (Double(arg[i + 1]) ?? 10, arg[i + 2]) }
let app = NSApplication.shared
app.setActivationPolicy(.regular)
let delegato = App(ip: ip, porta: porta, prova: prova)
app.delegate = delegato
app.run()

/// Solo per le misure (--prova-senza-…): toglie un pezzo alla volta del lavoro sul fotogramma.
enum Prova {
    static let senzaCodaReplay = CommandLine.arguments.contains("--prova-senza-codifica")
    static let senzaMiniature = CommandLine.arguments.contains("--prova-senza-miniature")
    static let senzaTrick = CommandLine.arguments.contains("--prova-senza-trick")
}
