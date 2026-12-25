// Pannello laterale nella finestra principale: comandi (REC, replay, grezzo/uscita, schermo intero),
// impostazioni dell'uscita e dati di trasmissione. Ogni modifica vale subito. Tasto D: mostra/nasconde.
import AppKit
import AVFoundation
import UniformTypeIdentifiers

/// Dati di trasmissione mostrati nella striscia sotto il video (aggiornati una volta al secondo).
struct DatiLink {
    var colore = NSColor.systemRed, stato = ""
    var mbit = 0.0, fps = 0.0
    var ricevuti = 0, persi = 0, salti = 0
    var ritardoMs = 0.0
    var obs = false
    var diretta = "off"
    var replaySec = 0.0
    var stabMs = 0.0
    var video = false
}

final class Pannello: NSObject {
    static let larghezza: CGFloat = 280
    let vista = NSView()
    private let scorri = NSScrollView()
    private var imp: Impostazioni
    private let cambiate: (Impostazioni) -> Void
    var azioneRallenty: () -> Void = {}
    var azioneRec: () -> Void = {}, azioneReplay: () -> Void = {}, azioneSchermo: () -> Void = {}
    var azioneDiretta: () -> Void = {}, azioneChiave: () -> Void = {}
    private let vai = NSButton(title: "Go live", target: nil, action: nil), statoDiretta = NSTextField(labelWithString: "Off")
    private let servizio = NSPopUpButton(), qualita = NSPopUpButton(), chiave = NSButton(title: "Stream key…", target: nil, action: nil)
    private let mic = NSPopUpButton(), micVol = NSSlider(), valMic = NSTextField(labelWithString: "")
    private let musica = NSPopUpButton(), musicaVol = NSSlider(), valMusica = NSTextField(labelWithString: "")
    private let livelloAudio = NSLevelIndicator()
    private var microfoni: [(String, String)] = [], inDiretta = false
    private static let kbit = [3000, 4500, 6000, 9000]

    // comandi
    /// Sorgente sempre in vista nella barra del titolo, anche col pannello chiuso (idea di Ivan, 21 dic 2026).
    let barraSorgente = NSStackView()
    private let sorgenteAlta = NSPopUpButton()
    private let scollegaAlto = NSButton(title: "Disconnect goggles", target: nil, action: nil)
    private let rec = NSButton(title: "● Record", target: nil, action: nil)
    private let salvaReplay = NSButton(title: "Save replay", target: nil, action: nil)
    private let rallenty = NSButton(title: "Slow-mo", target: nil, action: nil)
    private let finestraMostra = NSSegmentedControl(labels: ["Raw video", "Output"], trackingMode: .selectOne, target: nil, action: nil)
    private let schermoIntero = NSButton(title: "Full screen", target: nil, action: nil)
    // impostazioni
    private let stab = NSPopUpButton(), intensita = NSSlider()
    private let fisheye = NSButton(checkboxWithTitle: "Correct the lens (fisheye)", target: nil, action: nil)
    private let campo = NSSlider(), zoom = NSSlider(), formato = NSPopUpButton(), inquadratura = NSSlider()
    private let ricentra = NSButton(title: "Center", target: nil, action: nil)
    private let logo = NSButton(checkboxWithTitle: "Show logo", target: nil, action: nil), angolo = NSPopUpButton()
    private let logoImg = NSPopUpButton(), logoDim = NSSlider(), valLogo = NSTextField(labelWithString: "")
    private let registra = NSPopUpButton()
    private let luminosita = NSSlider(), contrasto = NSSlider(), saturazione = NSSlider()
    private let valLum = NSTextField(labelWithString: ""), valCon = NSTextField(labelWithString: ""), valSat = NSTextField(labelWithString: "")
    private let azzeraColori = NSButton(title: "Reset color", target: nil, action: nil)
    private let lut = NSPopUpButton(), lutForza = NSSlider(), valLut = NSTextField(labelWithString: "")
    private let hdmi = NSPopUpButton(), hdmiSorgente = NSPopUpButton()
    private let sorgente = NSPopUpButton(), indirizzo = NSTextField(string: "")
    // Sezione "Checked by IM-LINK" (come su Windows): si vede solo sui percorsi USB/IM-TAP.
    private let statoAdb = NSTextField(labelWithString: ""), statoGoggles = NSTextField(labelWithString: ""), statoImtap = NSTextField(labelWithString: "")
    private let checkSezione = NSStackView()
    private var ultimaSorgente = -1
    static let voceAuto = "Auto (USB)", voceLiveview = "G3 · DJI liveview", voceImtap = "G3 / N3 · IM-TAP"
    private var nomiSchermi: [String] = []
    private let replay = NSButton(checkboxWithTitle: "Keep the last 60 s (S saves, M slow-mo)", target: nil, action: nil)
    private let valIntensita = NSTextField(labelWithString: ""), valCampo = NSTextField(labelWithString: ""), valZoom = NSTextField(labelWithString: "")
    private let valInquadratura = NSTextField(labelWithString: "")
    // dati

    init(_ i: Impostazioni, cambiate: @escaping (Impostazioni) -> Void) {
        imp = i; self.cambiate = cambiate
        super.init()

        // --- comandi
        rec.bezelStyle = .rounded; rec.controlSize = .large; rec.font = .systemFont(ofSize: 14, weight: .bold)
        rec.bezelColor = .systemRed; rec.contentTintColor = .white
        salvaReplay.bezelStyle = .rounded; salvaReplay.controlSize = .large
        rallenty.bezelStyle = .rounded; rallenty.controlSize = .large
        schermoIntero.bezelStyle = .rounded
        finestraMostra.segmentDistribution = .fillEqually
        for (b, sel) in [(rec, #selector(premiRec)), (salvaReplay, #selector(premiReplay)), (rallenty, #selector(premiRallenty)), (schermoIntero, #selector(premiSchermo))] {
            b.target = self; b.action = sel
        }
        finestraMostra.target = self; finestraMostra.action = #selector(cambia(_:))
        rec.toolTip = "Start/stop recording (R)"; salvaReplay.toolTip = "Save the last 60 seconds (S)"
        rallenty.toolTip = "Slow-motion replay of the last seconds (M). Press again to go back to live."
        finestraMostra.toolTip = "What the window shows (U). Fly with Raw video: it has the lowest delay."
        schermoIntero.toolTip = "Full screen (F)"

        // --- impostazioni
        stab.addItems(withTitles: ["Off", "Instant (no delay)", "Smooth (+0.1–0.2 s)"])
        formato.addItems(withTitles: Formato.allCases.map(\.nome))
        angolo.addItems(withTitles: ["Top left", "Top right", "Bottom left", "Bottom right"])
        registra.addItems(withTitles: ["Output (as set here)", "Original from goggles", "Both (two files)", "Whole window (with panel)"])
        hdmiSorgente.addItems(withTitles: ["Output (clean, as set here)", "Raw video (lowest delay)"])
        sorgente.addItems(withTitles: [Pannello.voceLiveview, Pannello.voceImtap])
        sorgente.item(at: 0)?.toolTip = "DJI Goggles 3, stock: the DJI liveview, about 10 Mbit/s, on Wi-Fi or USB-C."
        sorgente.item(at: 1)?.toolTip = "DJI Goggles 3 with the IM-TAP mod: native video up to 60 Mbit/s."
        // Auto (24 dic 2026): sceglie da sola la sorgente sul cavo USB (SorgenteAuto.swift). Il Wi-Fi resta a mano.
        sorgente.insertItem(withTitle: Pannello.voceAuto, at: 0)
        sorgente.item(at: 0)?.toolTip = "Looks at the goggles on the USB-C cable and picks the source: stock G3, G3 / N3 with IM-TAP, or Integra. For Wi-Fi choose G3 · DJI liveview."
        sorgente.addItem(withTitle: SorgenteIntegra.voce)
        sorgente.lastItem?.toolTip = SorgenteIntegra.aiuto
        indirizzo.placeholderString = "127.0.0.1:5901"; indirizzo.font = .monospacedSystemFont(ofSize: 11, weight: .regular)
        indirizzo.toolTip = "IM-TAP stream address: leave the default."
        intensita.minValue = 0; intensita.maxValue = 1
        campo.minValue = 120; campo.maxValue = 175
        zoom.minValue = 1; zoom.maxValue = 2
        logoDim.minValue = 0.5; logoDim.maxValue = 2
        logoImg.lineBreakMode = .byTruncatingMiddle
        logoImg.widthAnchor.constraint(equalToConstant: 168).isActive = true
        vai.bezelStyle = .rounded; vai.controlSize = .large; vai.font = .systemFont(ofSize: 13, weight: .bold)
        vai.target = self; vai.action = #selector(premiDiretta)
        chiave.bezelStyle = .rounded; chiave.controlSize = .small; chiave.target = self; chiave.action = #selector(premiChiave)
        statoDiretta.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium); statoDiretta.textColor = .secondaryLabelColor
        statoDiretta.lineBreakMode = .byTruncatingTail
        statoDiretta.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        servizio.addItems(withTitles: Servizio.tutti.map(\.nome))
        qualita.addItems(withTitles: Pannello.kbit.map { String(format: "%g Mbit/s", Double($0) / 1000) })
        micVol.minValue = 0; micVol.maxValue = 2
        musicaVol.minValue = 0; musicaVol.maxValue = 1
        livelloAudio.levelIndicatorStyle = .continuousCapacity
        livelloAudio.minValue = 0; livelloAudio.maxValue = 1; livelloAudio.warningValue = 0.8; livelloAudio.criticalValue = 0.97
        for p in [mic, musica] { p.lineBreakMode = .byTruncatingMiddle; p.widthAnchor.constraint(equalToConstant: 168).isActive = true }
        microfoni = Audio.microfoni()
        for n in [NSNotification.Name.AVCaptureDeviceWasConnected, NSNotification.Name.AVCaptureDeviceWasDisconnected] {
            NotificationCenter.default.addObserver(forName: n, object: nil, queue: .main) { [weak self] _ in
                self?.microfoni = Audio.microfoni(); self?.mostraValori()
            }
        }
        luminosita.minValue = -1; luminosita.maxValue = 1
        contrasto.minValue = 0; contrasto.maxValue = 2
        saturazione.minValue = 0; saturazione.maxValue = 2
        azzeraColori.bezelStyle = .rounded; azzeraColori.controlSize = .small
        azzeraColori.target = self; azzeraColori.action = #selector(premiAzzera)
        lutForza.minValue = 0; lutForza.maxValue = 1
        lut.lineBreakMode = .byTruncatingMiddle
        lut.widthAnchor.constraint(equalToConstant: 168).isActive = true
        inquadratura.minValue = -1; inquadratura.maxValue = 1
        ricentra.bezelStyle = .rounded; ricentra.controlSize = .small; ricentra.font = .systemFont(ofSize: 11)
        ricentra.target = self; ricentra.action = #selector(premiRicentra); ricentra.refusesFirstResponder = true
        ricentra.toolTip = "Center the framing (0%)."
        for c in [servizio, qualita, mic, micVol, musica, musicaVol, stab, formato, angolo, logoImg, registra, lut, hdmi, hdmiSorgente, sorgente, indirizzo] as [NSControl] + [intensita, campo, zoom, inquadratura, luminosita, contrasto, saturazione, lutForza, logoDim, fisheye, logo, replay] {
            c.target = self; c.action = #selector(cambia(_:)); c.controlSize = .small
        }
        for s in [micVol, musicaVol, intensita, campo, zoom, inquadratura, luminosita, contrasto, saturazione, lutForza, logoDim] { s.isContinuous = true }
        for v in [valIntensita, valCampo, valZoom, valInquadratura, valLum, valCon, valSat, valLut, valLogo, valMic, valMusica] {
            v.font = .monospacedDigitSystemFont(ofSize: 11, weight: .regular); v.textColor = .secondaryLabelColor
            v.alignment = .right; v.widthAnchor.constraint(equalToConstant: 42).isActive = true
        }

        // Pannello unico (dal 23 dic 2026): tutte le sezioni in colonna che scorre, titoli gialli e qualche
        // riga di spiegazione sotto i comandi chiave (lo stile "di prima", che piaceva di più delle schede).
        let interno = Pannello.larghezza - 28
        var gruppi: [NSView] = []
        func riga(_ t: String, _ v: NSView, _ extra: NSView? = nil, aiuto: String? = nil) -> NSView {
            let l = NSTextField(labelWithString: t); l.font = .systemFont(ofSize: 12); l.textColor = .secondaryLabelColor
            l.widthAnchor.constraint(equalToConstant: 78).isActive = true
            let r = NSStackView(views: [l, v] + (extra.map { [$0] } ?? [])); r.spacing = 6
            r.widthAnchor.constraint(equalToConstant: interno).isActive = true
            if let a = aiuto { l.toolTip = a; if v.toolTip == nil { v.toolTip = a } }
            return r
        }
        func gruppo(_ t: String) -> NSView {
            let l = NSTextField(labelWithString: t.uppercased())
            l.font = .systemFont(ofSize: 11, weight: .bold); l.textColor = giallo
            gruppi.append(l)
            return l
        }
        // Riga di spiegazione sotto un comando (torna lo stile del pannello unico "di prima").
        func aiuto(_ t: String) -> NSView {
            let l = NSTextField(wrappingLabelWithString: t)
            l.font = .systemFont(ofSize: 11); l.textColor = .secondaryLabelColor; l.isSelectable = false
            l.preferredMaxLayoutWidth = interno; l.widthAnchor.constraint(equalToConstant: interno).isActive = true
            return l
        }
        func scheda(_ v: [NSView]) -> NSStackView {
            let s = NSStackView(views: v); s.orientation = .vertical; s.alignment = .leading; s.spacing = 7
            for (k, x) in v.enumerated() where k > 0 && gruppi.contains(where: { $0 === x }) { s.setCustomSpacing(18, after: v[k - 1]) }
            return s
        }
        func scheda2(_ a: NSView, _ b: NSView) -> NSStackView {
            let s = NSStackView(views: [a, b]); s.orientation = .vertical; s.alignment = .leading; s.spacing = 22; return s
        }
        sorgente.toolTip = "DJI liveview works with stock goggles. IM-TAP stream: native video, only for goggles with the IM-TAP mod."
        registra.toolTip = "What the R key records. Output = the video as set in Image, the same that OBS and the live stream get."
        replay.toolTip = "Keeps the last 60 seconds in memory: S saves them, M replays the last seconds in slow motion."
        stab.toolTip = "Instant adds no delay. Smooth is steadier but reaches OBS up to 0.2 s later."
        intensita.toolTip = "More strength = more crop = bigger shakes corrected."
        fisheye.toolTip = "Straightens fisheye video such as IM-TAP native video. The DJI liveview is already straight: leave it off."
        hdmi.toolTip = "Only the clean video goes there, full screen: no panel, no stats. Connect a TV or monitor to the Mac first."
        cartella.bezelStyle = .rounded; cartella.controlSize = .small; cartella.target = self; cartella.action = #selector(premiCartella)
        statoObs.font = .systemFont(ofSize: 12); statoObs.textColor = .labelColor
        statoObs.toolTip = "In OBS add a Syphon Client source and choose IM-LINK Mac."
        let scritta = NSTextField(labelWithString: "Source"); scritta.font = .systemFont(ofSize: 11); scritta.textColor = .secondaryLabelColor
        for v in sorgente.itemArray { sorgenteAlta.addItem(withTitle: v.title); sorgenteAlta.lastItem?.toolTip = v.toolTip }
        sorgenteAlta.controlSize = .small; sorgenteAlta.font = .systemFont(ofSize: 11); sorgenteAlta.refusesFirstResponder = true
        sorgenteAlta.target = self; sorgenteAlta.action = #selector(cambiaSorgenteAlta)
        sorgenteAlta.toolTip = "Where the video comes from."
        barraSorgente.setViews([scritta, sorgenteAlta], in: .leading); barraSorgente.spacing = 6
        barraSorgente.edgeInsets = NSEdgeInsets(top: 0, left: 8, bottom: 0, right: 10)
        scollegaAlto.bezelStyle = .rounded; scollegaAlto.controlSize = .small; scollegaAlto.font = .systemFont(ofSize: 11)
        scollegaAlto.refusesFirstResponder = true; scollegaAlto.target = self; scollegaAlto.action = #selector(premiScollega)
        scollegaAlto.toolTip = "Stops IM-TAP on the Integra and tells you when the cable can be unplugged."
        barraSorgente.addArrangedSubview(scollegaAlto)
        for v in [statoAdb, statoGoggles, statoImtap] { v.font = .monospacedSystemFont(ofSize: 12, weight: .semibold); v.alignment = .right }
        func rigaCheck(_ t: String, _ v: NSTextField) -> NSView {
            let l = NSTextField(labelWithString: t); l.font = .systemFont(ofSize: 12); l.textColor = .secondaryLabelColor
            l.setContentHuggingPriority(.defaultLow, for: .horizontal); l.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
            v.setContentHuggingPriority(.required, for: .horizontal)
            let r = NSStackView(views: [l, v]); r.distribution = .fill; r.spacing = 6
            r.widthAnchor.constraint(equalToConstant: interno).isActive = true
            return r
        }
        checkSezione.orientation = .vertical; checkSezione.alignment = .leading; checkSezione.spacing = 7
        checkSezione.setViews([gruppo("Checked by IM-LINK"), rigaCheck("adb on this PC", statoAdb),
                               rigaCheck("Goggles on the cable", statoGoggles), rigaCheck("IM-TAP on the goggles", statoImtap)], in: .leading)
        checkSezione.isHidden = true
        let righeFonte: [NSView] = [gruppo("Video source"), riga("Video from", sorgente), riga("Address", indirizzo, aiuto: "IM-TAP stream address: leave the default."), checkSezione]
        // Supporto in fondo alla scheda Source, come su Windows (Ivan, 22 dic 2026). Si apre solo col clic, mai da solo.
        let frase = NSTextField(wrappingLabelWithString: "IM-LINK is free, but new goggles to test cost money. If you like it, you can buy me a coffee.")
        frase.font = .systemFont(ofSize: 11); frase.textColor = .secondaryLabelColor; frase.isSelectable = false
        frase.preferredMaxLayoutWidth = interno; frase.widthAnchor.constraint(equalToConstant: interno).isActive = true
        supporto.bezelStyle = .rounded; supporto.controlSize = .small; supporto.target = self; supporto.action = #selector(premiSupporto)
        supporto.toolTip = "Opens buymeacoffee.com/imfpv in your browser."
        let fonte = scheda(righeFonte)
        let registro = scheda([gruppo("Recording"), riga("R records", registra), gruppo("Replay"), replay, cartella])
        let live = scheda([
            gruppo("Live streaming"), NSStackView(views: [vai, statoDiretta]),
            riga("Service", servizio), riga("Stream key", chiave), riga("Quality", qualita),
            aiuto("Pick about 2/3 of your upload speed."),
            gruppo("Audio"), riga("Microphone", mic), riga("Mic volume", micVol, valMic),
            riga("Music", musica, aiuto: "It repeats when it ends."), riga("Music volume", musicaVol, valMusica), riga("Level", livelloAudio),
        ])
        let immagine = scheda([
            gruppo("Stabilization"), riga("Mode", stab), riga("Strength", intensita, valIntensita),
            aiuto("Instant adds no delay. Smooth is steadier but reaches OBS up to 0.2 s later."),
            gruppo("Lens and framing"), fisheye,
            aiuto("Straightens fisheye video such as IM-TAP native video. The DJI liveview is already straight."),
            riga("Lens FOV", campo, valCampo), riga("Zoom", zoom, valZoom),
            riga("Format", formato), riga("Framing", inquadratura, { let st = NSStackView(views: [valInquadratura, ricentra]); st.spacing = 6; return st }(), aiuto: "Moves the crop left or right. Center resets it to 0%."),
        ])
        let colori = scheda([
            gruppo("Color"), riga("Brightness", luminosita, valLum), riga("Contrast", contrasto, valCon),
            riga("Saturation", saturazione, valSat), azzeraColori, riga("LUT", lut, aiuto: "A 3D LUT (.cube) applied to the output video."), riga("Amount", lutForza, valLut),
            gruppo("Logo"), NSStackView(views: [logo, angolo]), riga("Image", logoImg, aiuto: "A PNG with a transparent background works best."), riga("Size", logoDim, valLogo),
        ])
        modiFinestra.addItems(withTitles: ["One video (OSD)", "Raw + Output (Regia)"])
        modiFinestra.controlSize = .small; modiFinestra.target = self; modiFinestra.action = #selector(cambiaModi)
        modiFinestra.toolTip = "One video: it fills the window, data in the corners; U picks Raw or Output. Regia: Raw and Output side by side, replay strip and big buttons. W switches."
        let righeUscite: [NSView] = [
            gruppo("Window"), riga("Layout", modiFinestra),
            gruppo("OBS"), riga("Syphon", statoObs),
            gruppo("Second screen"), riga("Screen", hdmi), riga("Shows", hdmiSorgente),
        ]
        // Telefoni sulla stessa rete (0.15): QR da inquadrare, il video si apre nel browser del telefono.
        condividi.target = self; condividi.action = #selector(premiCondividi); condividi.controlSize = .small
        condividi.toolTip = "Phones on the same Wi-Fi as this Mac watch the output video in their browser, no app needed. On the field: turn on your phone's hotspot and connect the Mac and the other phones to it."
        qrVista.imageScaling = .scaleProportionallyUpOrDown; qrVista.isHidden = true
        qrVista.widthAnchor.constraint(equalToConstant: 220).isActive = true; qrVista.heightAnchor.constraint(equalToConstant: 220).isActive = true
        qrVista.wantsLayer = true; qrVista.layer?.backgroundColor = NSColor.white.cgColor; qrVista.layer?.cornerRadius = 6
        indirizzoTel.font = .monospacedSystemFont(ofSize: 11, weight: .regular); indirizzoTel.isSelectable = true
        indirizzoTel.textColor = .labelColor; indirizzoTel.isHidden = true
        statoTel.font = .systemFont(ofSize: 11); statoTel.textColor = .secondaryLabelColor
        statoTel.preferredMaxLayoutWidth = interno; statoTel.widthAnchor.constraint(equalToConstant: interno).isActive = true
        let telefoni = scheda([gruppo("Phones · same Wi-Fi"), condividi, qrVista, indirizzoTel, statoTel,
            aiuto("Phones can't open the page? On first launch click Allow when macOS asks to accept incoming connections, or allow IM-LINK in System Settings › Network › Firewall. The phone must be on the same Wi-Fi.")])
        let uscite = scheda(righeUscite)
        let sostegno = scheda([gruppo("Support"), frase, supporto])
        // Una sezione alla volta, scelta dalla striscia di icone a destra (Fianco.swift, 24 dic 2026). Lo stile resta quello
        // del pannello unico: titoli gialli e spiegazioni. Si scorre solo se la finestra è troppo bassa.
        pagine = [scheda2(fonte, sostegno), immagine, colori, registro, live, telefoni, uscite]
        for (k, p) in pagine.enumerated() { p.isHidden = k != aperta }

        let col = NSStackView(views: pagine)
        col.orientation = .vertical; col.alignment = .leading; col.spacing = 18
        col.edgeInsets = NSEdgeInsets(top: 12, left: 14, bottom: 16, right: 14)
        col.translatesAutoresizingMaskIntoConstraints = false

        let documento = NSView(); documento.translatesAutoresizingMaskIntoConstraints = false
        documento.addSubview(col)
        NSLayoutConstraint.activate([
            col.topAnchor.constraint(equalTo: documento.topAnchor), col.leadingAnchor.constraint(equalTo: documento.leadingAnchor),
            col.trailingAnchor.constraint(equalTo: documento.trailingAnchor), col.bottomAnchor.constraint(equalTo: documento.bottomAnchor),
        ])
        let clip = Capovolta()
        scorri.contentView = clip
        scorri.documentView = documento
        scorri.hasVerticalScroller = true; scorri.autohidesScrollers = true
        scorri.drawsBackground = false
        scorri.scrollerStyle = .overlay
        vista.wantsLayer = true; vista.layer?.backgroundColor = NSColor(white: 0.11, alpha: 1).cgColor
        let bordo = NSBox(); bordo.boxType = .separator
        for v in [scorri, bordo] { v.translatesAutoresizingMaskIntoConstraints = false; vista.addSubview(v) }
        NSLayoutConstraint.activate([
            scorri.topAnchor.constraint(equalTo: vista.topAnchor, constant: 8),
            scorri.leadingAnchor.constraint(equalTo: vista.leadingAnchor), scorri.trailingAnchor.constraint(equalTo: vista.trailingAnchor),
            scorri.bottomAnchor.constraint(equalTo: vista.bottomAnchor),
            bordo.leadingAnchor.constraint(equalTo: vista.leadingAnchor), bordo.topAnchor.constraint(equalTo: vista.topAnchor),
            bordo.bottomAnchor.constraint(equalTo: vista.bottomAnchor), bordo.widthAnchor.constraint(equalToConstant: 1),
        ])
        NSLayoutConstraint.activate([
            documento.leadingAnchor.constraint(equalTo: clip.leadingAnchor),
            documento.trailingAnchor.constraint(equalTo: clip.trailingAnchor),
            documento.topAnchor.constraint(equalTo: clip.topAnchor),
        ])
        mostraValori()
    }

    /// Sezioni e icone della striscia a destra, nello stesso ordine di `pagine`.
    static let voci: [(nome: String, simbolo: String, aiuto: String)] = [
        ("Source", "cable.connector", "Where the video comes from"),
        ("Image", "camera.aperture", "Stabilization, lens, zoom and format"),
        ("Color", "slider.horizontal.3", "Color, LUT and logo"),
        ("Record", "record.circle", "What gets recorded, replay and recordings folder"),
        ("Live", "dot.radiowaves.left.and.right", "Live streaming, microphone and music"),
        ("Phones", "qrcode", "Share the video to phones with a QR code"),
        ("Output", "rectangle.on.rectangle", "Window layout, OBS and second screen"),
    ]
    static let kRecord = 3, kLive = 4, kPhones = 5
    private var pagine: [NSView] = []
    private(set) var aperta = min(6, max(0, UserDefaults.standard.integer(forKey: "schedaPannello")))
    /// Mostra una sola sezione.
    func apri(_ k: Int, ricorda: Bool = true) {
        guard pagine.indices.contains(k) else { return }
        aperta = k
        for (i, p) in pagine.enumerated() { p.isHidden = i != k }
        if ricorda { UserDefaults.standard.set(k, forKey: "schedaPannello") }
        inCima()
    }
    private let cartella = NSButton(title: "Open recordings folder", target: nil, action: nil)
    private let supporto = NSButton(title: "Support IM-LINK ☕", target: nil, action: nil)
    @objc private func premiSupporto() { NSWorkspace.shared.open(App.linkSupporto) }
    private let statoObs = NSTextField(labelWithString: "—")
    private let condividi = NSButton(checkboxWithTitle: "Share video to phones", target: nil, action: nil)
    private let qrVista = NSImageView(), indirizzoTel = NSTextField(labelWithString: "")
    private let statoTel = NSTextField(wrappingLabelWithString: "Off. Turn it on and scan the code with the phone camera.")
    private var ultimoIndirizzoTel: String?
    var azioneCondividi: (Bool) -> Void = { _ in }
    @objc private func premiCondividi() { azioneCondividi(condividi.state == .on) }
    /// indirizzo nil = spenta o senza rete; errore = motivo da mostrare.
    /// Sezione "Checked by IM-LINK" nella tab Source: si vede solo sui percorsi USB/IM-TAP.
    func diagnostica(_ s: Diagnostica.Stato, mostra: Bool) {
        checkSezione.isHidden = !mostra
        func set(_ l: NSTextField, _ ok: Bool, _ si: String, _ no: String) {
            l.stringValue = ok ? si : no; l.textColor = ok ? .systemGreen : .systemRed
        }
        set(statoAdb, s.adb, "found", "missing")
        set(statoGoggles, s.goggles, "connected", "not found")
        set(statoImtap, s.imtap, "installed", "not found")
    }

    func condivisione(accesa: Bool, indirizzo: String?, telefoni: Int, errore: String?) {
        condividi.state = accesa ? .on : .off
        if indirizzo != ultimoIndirizzoTel {
            ultimoIndirizzoTel = indirizzo
            qrVista.image = indirizzo.flatMap { Condivisione.qr($0, lato: 220) }
        }
        qrVista.isHidden = indirizzo == nil; indirizzoTel.isHidden = indirizzo == nil
        indirizzoTel.stringValue = indirizzo ?? ""
        if !accesa { statoTel.stringValue = "Off. Turn it on and scan the code with the phone camera." }
        else if let e = errore { statoTel.stringValue = "Not available: \(e)." }
        else if indirizzo == nil { statoTel.stringValue = "Waiting for a network: connect the Mac to Wi-Fi or to your phone's hotspot." }
        else { statoTel.stringValue = telefoni == 0 ? "Scan with the phone camera. The phone must be on the same Wi-Fi." : (telefoni == 1 ? "1 phone watching" : "\(telefoni) phones watching") }
        statoTel.textColor = accesa && telefoni > 0 ? .systemGreen : .secondaryLabelColor
    }
    var azioneCartella: () -> Void = {}
    private let modiFinestra = NSPopUpButton()
    var azioneModi: (Int) -> Void = { _ in }
    @objc private func cambiaModi() { azioneModi(modiFinestra.indexOfSelectedItem) }
    func modi(_ k: Int) { modiFinestra.selectItem(at: k) }
    @objc private func premiCartella() { azioneCartella() }

    /// Apre una sezione per nome (prove da riga di comando): non cambia quella ricordata.
    func scheda(_ nome: String) {
        guard let k = Pannello.voci.firstIndex(where: { $0.nome.lowercased() == nome.lowercased() }) else { return }
        apri(k, ricorda: false)
    }

    /// All'avvio il pannello parte dall'alto.
    func inCima() {
        vista.layoutSubtreeIfNeeded()
        scorri.contentView.scroll(to: .zero)
        scorri.reflectScrolledClipView(scorri.contentView)
    }

    /// Clip view con l'origine in alto, così il pannello parte dall'alto e scorre verso il basso.
    private final class Capovolta: NSClipView { override var isFlipped: Bool { true } }

    private func mostraValori() {
        stab.selectItem(at: imp.stabilizzazione.rawValue)
        intensita.doubleValue = imp.intensita; valIntensita.stringValue = String(format: "%.0f%%", imp.intensita * 100)
        fisheye.state = imp.fisheye ? .on : .off
        campo.doubleValue = imp.campoLente; valCampo.stringValue = String(format: "%.0f°", imp.campoLente)
        zoom.doubleValue = imp.zoom; valZoom.stringValue = String(format: "%.2f×", imp.zoom)
        formato.selectItem(at: imp.formato.rawValue)
        inquadratura.doubleValue = imp.inquadratura; valInquadratura.stringValue = String(format: "%+.0f%%", imp.inquadratura * 100)
        logo.state = imp.logo ? .on : .off
        angolo.selectItem(at: imp.angoloLogo)
        registra.selectItem(at: imp.registra.rawValue)
        luminosita.doubleValue = imp.luminosita; valLum.stringValue = String(format: "%+.0f%%", imp.luminosita * 100)
        contrasto.doubleValue = imp.contrasto; valCon.stringValue = String(format: "%.0f%%", imp.contrasto * 100)
        saturazione.doubleValue = imp.saturazione; valSat.stringValue = String(format: "%.0f%%", imp.saturazione * 100)
        azzeraColori.isEnabled = imp.luminosita != 0 || imp.contrasto != 1 || imp.saturazione != 1
        lut.removeAllItems()
        lut.addItem(withTitle: "Off")
        if !imp.lut.isEmpty {
            lut.menu?.addItem(withTitle: (imp.lut as NSString).lastPathComponent, action: nil, keyEquivalent: "")
            lut.selectItem(at: 1)
        }
        lut.menu?.addItem(withTitle: "Choose .cube file…", action: nil, keyEquivalent: "")
        lutForza.doubleValue = imp.lutForza; valLut.stringValue = String(format: "%.0f%%", imp.lutForza * 100)
        lutForza.isEnabled = !imp.lut.isEmpty
        replay.state = imp.replay ? .on : .off
        finestraMostra.selectedSegment = imp.mostraUscita ? 1 : 0
        intensita.isEnabled = imp.stabilizzazione != .spenta
        campo.isEnabled = imp.fisheye
        servizio.selectItem(at: imp.servizio)
        qualita.selectItem(at: Pannello.kbit.firstIndex(of: imp.kbit) ?? 2)
        mic.removeAllItems(); mic.addItem(withTitle: "Off")
        for (_, n) in microfoni { mic.menu?.addItem(withTitle: n, action: nil, keyEquivalent: "") }
        if let k = microfoni.firstIndex(where: { $0.0 == imp.audio.mic }) { mic.selectItem(at: k + 1) }
        else if !imp.audio.mic.isEmpty { mic.menu?.addItem(withTitle: "Not connected", action: nil, keyEquivalent: ""); mic.selectItem(at: microfoni.count + 1) }
        musica.removeAllItems(); musica.addItem(withTitle: "Off")
        if !imp.audio.musica.isEmpty {
            musica.menu?.addItem(withTitle: (imp.audio.musica as NSString).lastPathComponent, action: nil, keyEquivalent: "")
            musica.selectItem(at: 1)
        }
        musica.menu?.addItem(withTitle: "Choose audio file…", action: nil, keyEquivalent: "")
        micVol.doubleValue = imp.audio.micVol; valMic.stringValue = String(format: "%.0f%%", imp.audio.micVol * 100)
        musicaVol.doubleValue = imp.audio.musicaVol; valMusica.stringValue = String(format: "%.0f%%", imp.audio.musicaVol * 100)
        micVol.isEnabled = !imp.audio.mic.isEmpty; musicaVol.isEnabled = !imp.audio.musica.isEmpty
        for c in [servizio, qualita, chiave, formato] as [NSControl] { c.isEnabled = !inDiretta }
        // Il framing sposta il ritaglio solo quando il formato taglia i lati (9:16, 1:1) o c'è zoom.
        // In 16:9 e 4:3 non fa nulla: slider e "Center" disattivati, così non lo si scentra per sbaglio.
        let framingUtile = imp.formato == .f9x16 || imp.formato == .f1x1 || imp.zoom > 1
        inquadratura.isEnabled = framingUtile; ricentra.isEnabled = framingUtile
        angolo.isEnabled = imp.logo
        logoImg.removeAllItems()
        logoImg.addItem(withTitle: "IMFPV")
        if !imp.logoFile.isEmpty { logoImg.menu?.addItem(withTitle: imp.logoNome, action: nil, keyEquivalent: "") }
        logoImg.menu?.addItem(withTitle: "Choose image…", action: nil, keyEquivalent: "")
        logoImg.selectItem(at: imp.logoMio && !imp.logoFile.isEmpty ? 1 : 0)
        logoDim.doubleValue = imp.logoDim; valLogo.stringValue = String(format: "%.0f%%", imp.logoDim * 100)
        logoDim.isEnabled = imp.logo
        salvaReplay.isEnabled = imp.replay; rallenty.isEnabled = imp.replay
        hdmi.removeAllItems()
        hdmi.addItem(withTitle: "Off")
        if nomiSchermi.isEmpty { hdmi.addItem(withTitle: "No external screen"); hdmi.lastItem?.isEnabled = false }
        hdmi.addItems(withTitles: nomiSchermi)
        hdmi.autoenablesItems = false
        if !imp.hdmiSchermo.isEmpty {
            if !nomiSchermi.contains(imp.hdmiSchermo) { hdmi.addItem(withTitle: imp.hdmiSchermo + " (not connected)") }
            hdmi.selectItem(at: hdmi.numberOfItems - 1)
            if let i = nomiSchermi.firstIndex(of: imp.hdmiSchermo) { hdmi.selectItem(withTitle: nomiSchermi[i]) }
        } else { hdmi.selectItem(at: 0) }
        hdmiSorgente.selectItem(at: imp.hdmiUscita ? 0 : 1)
        sorgente.selectItem(withTitle: imp.imtap ? Pannello.voceImtap : Pannello.voceLiveview)
        var ind = imp.imtapIndirizzo
        indirizzo.placeholderString = "127.0.0.1:5901"
        if imp.imtap && imp.integra { sorgente.selectItem(withTitle: SorgenteIntegra.voce); ind = ""; indirizzo.placeholderString = "USB-C cable (adb)" }
        if imp.auto { sorgente.selectItem(withTitle: Pannello.voceAuto); ind = ""; indirizzo.placeholderString = "USB-C cable" }
        if indirizzo.currentEditor() == nil || sorgente.indexOfSelectedItem != ultimaSorgente { indirizzo.stringValue = ind }
        ultimaSorgente = sorgente.indexOfSelectedItem
        sorgenteAlta.selectItem(at: ultimaSorgente)
        indirizzo.isEnabled = imp.imtap
        if imp.auto || (imp.imtap && imp.integra) { indirizzo.isEnabled = false }
        scollegaAlto.isHidden = !(imp.imtap && imp.integra)
        scollegaAlto.title = SorgenteIntegra.scollegata ? "Connect goggles" : "Disconnect goggles"
        hdmiSorgente.isEnabled = !imp.hdmiSchermo.isEmpty
    }

    func imposta(_ i: Impostazioni) { imp = i; mostraValori() }

    /// Schermi esterni disponibili per l'uscita HDMI (quello della finestra principale escluso).
    func schermi(_ nomi: [String]) { nomiSchermi = nomi; mostraValori() }

    /// Stato del pulsante REC: nil = fermo, altrimenti il tempo trascorso.
    func registrazione(_ secondi: Int?) {
        if let s = secondi {
            rec.title = String(format: "■ Stop  %d:%02d", s / 60, s % 60)
            rec.bezelColor = NSColor(calibratedRed: 0.55, green: 0, blue: 0, alpha: 1)
        } else {
            rec.title = "● Record"
            rec.bezelColor = .systemRed
        }
    }

    func dati(_ d: DatiLink) {
        statoObs.stringValue = d.obs ? "Connected" : "Not connected"
        statoObs.textColor = d.obs ? .systemGreen : .secondaryLabelColor
    }

    /// Solo prove: come scegliere un logo dal pannello.
    func provaLogo(_ u: URL) { usaLogo(u); mostraValori(); cambiate(imp) }
    /// Solo prove: scorre fino ai colori; con `azzera` preme davvero i comandi.
    func provaColori(azzera: Bool) {
        scheda("Color")
        vista.layoutSubtreeIfNeeded()
        let r = azzeraColori.convert(azzeraColori.bounds, to: scorri.documentView)
        scorri.documentView?.scrollToVisible(r.insetBy(dx: 0, dy: -150))
        if azzera { azzeraColori.performClick(nil) } else { luminosita.doubleValue = 0.3; luminosita.sendAction(luminosita.action, to: luminosita.target) }
    }
    @objc private func premiAzzera() {
        imp.luminosita = 0; imp.contrasto = 1; imp.saturazione = 1
        mostraValori()
        cambiate(imp)
    }
    @objc private func premiRec() { azioneRec() }
    @objc private func premiReplay() { azioneReplay() }
    @objc private func premiRallenty() { azioneRallenty() }
    @objc private func premiSchermo() { azioneSchermo() }

    private func scegliMusica() {
        let o = NSOpenPanel()
        o.allowedContentTypes = [.audio]
        o.message = "Choose the music for the live stream. It repeats when it ends."
        if o.runModal() == .OK, let u = o.url { imp.audio.musica = u.path }
        mostraValori()
        cambiate(imp)
    }

    private func scegliMic(_ k: Int) {
        guard k >= 1, k <= microfoni.count else {
            if k == 0 { imp.audio.mic = "" }
            mostraValori(); return cambiate(imp)
        }
        let id = microfoni[k - 1].0
        AVCaptureDevice.requestAccess(for: .audio) { ok in
            DispatchQueue.main.async { [self] in
                if ok { imp.audio.mic = id }
                mostraValori(); cambiate(imp)
                guard !ok else { return }
                let a = NSAlert(); a.messageText = "The microphone is blocked"
                a.informativeText = "Turn on IM-LINK Mac in System Settings › Privacy & Security › Microphone."
                a.runModal()
            }
        }
    }

    /// Stato della diretta, una volta al secondo.
    func diretta(_ d: Diretta.Stato) {
        if d.attiva != inDiretta { inDiretta = d.attiva; mostraValori() }
        vai.title = d.attiva ? "■ End live" : "Go live"
        vai.bezelColor = d.attiva ? .systemRed : nil
        statoDiretta.stringValue = d.inOnda ? String(format: "● %d:%02d  %.1f Mbit/s", d.secondi / 60, d.secondi % 60, d.mbit) : d.testo
        statoDiretta.textColor = d.inOnda ? .systemRed : .secondaryLabelColor
    }
    func livello(_ p: Float) { livelloAudio.doubleValue = Double(p) }

    @objc private func premiDiretta() { azioneDiretta() }
    @objc private func premiChiave() { azioneChiave() }

    private func scegliLogo() {
        let o = NSOpenPanel()
        o.allowedContentTypes = [.image]
        o.message = "Choose your logo. A PNG with a transparent background works best."
        if o.runModal() == .OK, let u = o.url { usaLogo(u) }
        mostraValori()
        cambiate(imp)
    }

    /// Ne tiene una copia: il logo resta anche se poi sposti o cancelli il file originale.
    func usaLogo(_ u: URL) {
        do {
            guard let img = NSImage(contentsOf: u), let g = Uscita.disegnaLogo(img, tondo: false)?.makeImage(),
                  let png = NSBitmapImageRep(cgImage: g).representation(using: .png, properties: [:])
            else { throw CocoaError(.fileReadCorruptFile) }
            let dir = try FileManager.default.url(for: .applicationSupportDirectory, in: .userDomainMask, appropriateFor: nil, create: true)
                .appendingPathComponent("IM-LINK Mac")
            try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
            let f = dir.appendingPathComponent("logo-\(Int(Date().timeIntervalSince1970 * 1000)).png")
            try png.write(to: f)
            let vecchio = imp.logoFile
            imp.logoFile = f.path; imp.logoNome = u.lastPathComponent; imp.logoMio = true; imp.logo = true
            if (vecchio as NSString).deletingLastPathComponent == dir.path { try? FileManager.default.removeItem(atPath: vecchio) }
        } catch {
            let a = NSAlert(); a.messageText = "Cannot use this image"; a.informativeText = "Try a PNG or JPG file."; a.runModal()
        }
    }

    private func scegliLut() {
        let o = NSOpenPanel()
        o.allowedContentTypes = [UTType(filenameExtension: "cube") ?? .data]
        o.message = "Choose a 3D LUT (.cube) for the output video"
        if o.runModal() == .OK, let u = o.url { imp.lut = u.path; imp.lutForza = 1 }
        mostraValori()
        cambiate(imp)
    }

    @objc private func cambia(_ s: Any?) {
        if (s as? NSPopUpButton) === lut {
            if lut.indexOfSelectedItem == lut.numberOfItems - 1 { return scegliLut() }
            if lut.indexOfSelectedItem == 0 { imp.lut = "" }
        }
        if (s as? NSPopUpButton) === logoImg {
            if logoImg.indexOfSelectedItem == logoImg.numberOfItems - 1 { return scegliLogo() }
            imp.logoMio = logoImg.indexOfSelectedItem == 1
        }
        if (s as? NSPopUpButton) === mic { return scegliMic(mic.indexOfSelectedItem) }
        if (s as? NSPopUpButton) === musica {
            if musica.indexOfSelectedItem == musica.numberOfItems - 1 { return scegliMusica() }
            if musica.indexOfSelectedItem == 0 { imp.audio.musica = "" }
        }
        imp.servizio = max(0, servizio.indexOfSelectedItem)
        imp.kbit = Pannello.kbit[max(0, qualita.indexOfSelectedItem)]
        imp.audio.micVol = (micVol.doubleValue * 100).rounded() / 100
        imp.audio.musicaVol = (musicaVol.doubleValue * 100).rounded() / 100
        imp.logoDim = (logoDim.doubleValue * 100).rounded() / 100
        imp.lutForza = lutForza.doubleValue
        // passi dell'1%: così si torna esattamente a "com'è"
        imp.luminosita = (luminosita.doubleValue * 100).rounded() / 100
        imp.contrasto = (contrasto.doubleValue * 100).rounded() / 100
        imp.saturazione = (saturazione.doubleValue * 100).rounded() / 100
        imp.stabilizzazione = Stabilizzazione(rawValue: stab.indexOfSelectedItem) ?? .spenta
        imp.intensita = intensita.doubleValue
        imp.fisheye = fisheye.state == .on
        imp.campoLente = campo.doubleValue.rounded()
        imp.zoom = (zoom.doubleValue * 100).rounded() / 100
        imp.formato = Formato(rawValue: formato.indexOfSelectedItem) ?? .f4x3
        imp.inquadratura = inquadratura.doubleValue
        imp.logo = logo.state == .on
        imp.angoloLogo = angolo.indexOfSelectedItem
        imp.registra = CosaRegistrare(rawValue: registra.indexOfSelectedItem) ?? .uscita
        imp.replay = replay.state == .on
        imp.mostraUscita = finestraMostra.selectedSegment == 1
        if let t = hdmi.titleOfSelectedItem, nomiSchermi.contains(t) { imp.hdmiSchermo = t }
        else if hdmi.indexOfSelectedItem == 0 { imp.hdmiSchermo = "" }
        imp.hdmiUscita = hdmiSorgente.indexOfSelectedItem == 0
        let scelta = sorgente.indexOfSelectedItem, cambiata = scelta != ultimaSorgente
        let titolo = sorgente.titleOfSelectedItem
        let a = indirizzo.stringValue.trimmingCharacters(in: .whitespaces)
        imp.auto = titolo == Pannello.voceAuto
        if imp.auto {
            if cambiata { imp.applicaAuto(nil) }    // poi la sorgente la mette main.swift, entro un secondo
        } else {
            imp.imtap = titolo != Pannello.voceLiveview
            imp.integra = titolo == SorgenteIntegra.voce
            if !cambiata && titolo == Pannello.voceImtap { imp.imtapIndirizzo = a.isEmpty ? "127.0.0.1:5901" : a }   // cambiando sorgente il campo ha ancora l'indirizzo dell'altra
        }
        if cambiata { SorgenteIntegra.scollegata = false }      // scegliendo la sorgente si ricollega
        mostraValori()
        cambiate(imp)
    }
    @objc private func premiRicentra() { inquadratura.doubleValue = 0; cambia(nil) }
    @objc private func premiScollega() {
        SorgenteIntegra.scollegata.toggle()
        mostraValori()
        cambiate(imp)
    }
    @objc private func cambiaSorgenteAlta() {
        sorgente.selectItem(at: sorgenteAlta.indexOfSelectedItem)
        cambia(sorgente)
    }
}
