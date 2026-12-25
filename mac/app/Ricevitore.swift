// IM-LINK Mac — ricezione UDP dai Goggles 3 (Share Liveview).
// Stessa logica e stessi byte di bin/glz-wifi-rx, copiati dalla cattura DJI Fly del 7 dic 2026:
// cambiano solo sessione e contatori. Nessun comando ai goggles: solo avvio e conferme.
import Foundation
import AVFoundation

func adesso() -> Double { Double(DispatchTime.now().uptimeNanoseconds) / 1e9 }

func esadecimale(_ s: String) -> [UInt8] {
    let c = Array(s)
    return stride(from: 0, to: c.count, by: 2).map { UInt8(String(c[$0...$0 + 1]), radix: 16)! }
}

enum Stato { case senzaRete, attesa, muto, video }
enum Via { case wifi, usb, imtap, demo }

struct Statistiche {
    var stato = Stato.senzaRete
    var via = Via.wifi
    var erroreUsb = ""                                   // ultimo problema col cavo, per le prove
    var codec = ""                                       // IM-TAP: "H.264" o "H.265", visto nel flusso
    var pronto = false                                   // i goggles hanno risposto: si può accendere la O4 (Semaforo.swift)
    var byte = 0, persi = 0, ricevuti = 0, salti = 0     // totali dall'avvio dell'app
}

final class Ricevitore {
    static let avvio = esadecimale("3080f37f0000003c98ff64006400c005140000640000019001c00514000064"
        + "0014006400c00514000064000101040102")
    static let conferma = esadecimale("2280f37f0000042a180018000000000098ff98ff0000000098ff98ff000000000000")
    static let seme: UInt16 = 0xff98
    static let attesaBuco = 0.080      // attesa di un pacchetto mancante prima di saltarlo
    // Se la decodifica resta indietro più di così si butta e si riparte dal prossimo SPS.
    // Si misura il tempo e non i byte: con video pesanti un solo fotogramma intero (280 KB)
    // riempiva quasi il vecchio limite di 400 KB e l'app non riusciva più a ripartire (dic 2026).
    static let maxAttesa = 0.4         // secondi
    static let maxArretrato = 6_000_000 // byte, solo per non riempire la memoria
    // IM-TAP (G3, N3): il flusso non ha fotogrammi interi, quindi buttare anche un solo pezzo sporca l'immagine finché la O4
    // non riparte (misurato il 24 dic 2026). Si decodifica tutto e si mostrano meno immagini (main.immagine) finché non si
    // recupera. Il limite serve solo se il Mac non ce la fa proprio: meglio sporco che indietro di molti secondi.
    static let maxAttesaTap = 5.0
    static let maxArretratoTap = 48_000_000

    let ip: String, porta: UInt16
    var consuma: (([UInt8], Bool, Double) -> Void)?      // dati, "c'è stato un salto", ora di arrivo

    private let lucchetto = NSLock()
    private var st = Statistiche()
    private let coda = NSCondition()
    private var pezzi: [([UInt8], Bool, Double)] = []
    private var arretrato = 0
    private var inLavoro: Double?      // ora di arrivo del pezzo che si sta decodificando
    private var cercaSPS = true        // si parte (o riparte) solo da un SPS
    private var salto = false
    private var hevcCoda = false       // i pezzi in coda vengono da IM-TAP
    private var codecNoto = false
    private var flussoH265 = false     // IM-TAP: il flusso è H.265 (altrimenti H.264), visto dal primo SPS/VPS
    private var ricollegaOra = false
    private var maxRitardo = 0.0
    private var nascondi = 0.0         // fino a quando non mostrare le immagini (flusso che si ricostruisce a strisce)
    func nascondiPer(_ s: Double) { coda.lock(); nascondi = adesso() + s; coda.unlock() }
    var daNascondere: Bool { coda.lock(); defer { coda.unlock() }; return nascondi > adesso() }
    /// Ritardo massimo della coda verso la decodifica dall'ultima lettura (s): solo per il registro.
    func prendiMaxRitardo() -> Double { coda.lock(); defer { maxRitardo = 0; coda.unlock() }; return maxRitardo }

    /// IM-TAP: chiude la connessione e si ricollega subito. A ogni nuova connessione il tap manda un
    /// fotogramma chiave: serve per cominciare il file "originale" (RegNativo).
    func ricollega() { coda.lock(); ricollegaOra = true; coda.unlock() }
    /// Il prossimo pezzo in coda deve cominciare da un SPS/VPS (nuova connessione).
    /// Il codec si riconosce da capo: se era lo stesso di prima la scritta restava vuota o "H.264" (21 dic 2026).
    func ripartiDaSPS() { coda.lock(); cercaSPS = true; codecNoto = false; coda.unlock() }
    func prendiRicollega() -> Bool { coda.lock(); defer { ricollegaOra = false; coda.unlock() }; return ricollegaOra }

    /// Decoder da usare: 0 = H.264 in software (liveview DJI), 1 = H.265 hardware, 2 = H.264 software con thread per slice.
    var modoDecoder: Int32 {
        coda.lock(); defer { coda.unlock() }
        return hevcCoda ? (flussoH265 ? 1 : 2) : 0
    }

    /// IM-TAP: legge un flusso H.264 o H.265 Annex-B su TCP (fino a 60 Mbit/s) invece del liveview DJI.
    /// Il flusso viene dai goggles con IM-TAP; l'app non manda niente ai goggles, legge e basta.
    var imtap: Bool {
        get { coda.lock(); defer { coda.unlock() }; return hevcCoda }
        set {
            coda.lock()
            if newValue != hevcCoda {
                hevcCoda = newValue
                arretrato -= pezzi.reduce(0) { $0 + $1.0.count }
                pezzi.removeAll(); cercaSPS = true
            }
            coda.unlock()
            cambia { $0.via = newValue ? .imtap : .wifi; $0.stato = .senzaRete; $0.erroreUsb = ""; $0.pronto = false }
        }
    }
    /// Prova senza goggles (18 dic 2026): un video DVR (.mp4, H.264 o H.265) letto in ciclo al suo ritmo,
    /// come se arrivasse da IM-TAP. nil = goggles.
    private var _demo: URL?
    var demo: URL? {
        get { lucchetto.lock(); defer { lucchetto.unlock() }; return _demo }
        set {
            lucchetto.lock(); _demo = newValue; lucchetto.unlock()
            if newValue != nil { imtap = true; cambia { $0.via = .demo; $0.stato = .attesa; $0.codec = ""; $0.erroreUsb = "" } }
            coda.lock(); arretrato -= pezzi.reduce(0) { $0 + $1.0.count }; pezzi.removeAll(); cercaSPS = true; codecNoto = false; coda.unlock()
        }
    }
    private var _indirizzo = "127.0.0.1:5901"
    var imtapIndirizzo: String {
        get { lucchetto.lock(); defer { lucchetto.unlock() }; return _indirizzo }
        set { lucchetto.lock(); _indirizzo = newValue; lucchetto.unlock() }
    }

    init(ip: String, porta: UInt16) { self.ip = ip; self.porta = porta }

    var statistiche: Statistiche { lucchetto.lock(); defer { lucchetto.unlock() }; return st }
    func cambia(_ f: (inout Statistiche) -> Void) { lucchetto.lock(); f(&st); lucchetto.unlock() }

    func parti() {
        // Due thread: se la decodifica rallenta, le conferme ai goggles continuano.
        let rx = Thread { [unowned self] in self.ricevi() }
        rx.qualityOfService = .userInteractive; rx.name = "ricezione"; rx.start()
        let de = Thread { [unowned self] in self.svuota() }
        de.qualityOfService = .userInteractive; de.name = "decodifica"; de.stackSize = 4 << 20; de.start()
        let tc = Thread { [unowned self] in self.riceviImtap() }
        tc.qualityOfService = .userInteractive; tc.name = "imtap"; tc.start()
    }

    /// Solo prove: legge un file H.264 (Annex-B) al posto dei goggles, al ritmo dato, in ciclo.
    /// Serve per provare la stabilizzazione su un volo vero registrato come "Original from goggles".
    func daFile(_ percorso: String, fps: Double) {
        guard let d = FileManager.default.contents(atPath: percorso) else { return print("file non trovato: \(percorso)") }
        let b = [UInt8](d)
        // inizio di ogni fotogramma: start code + slice (tipo 1 o 5) con first_mb_in_slice = 0
        var inizi: [Int] = []
        var i = 0, inizioParametri = -1
        while i + 4 < b.count {
            if b[i] == 0, b[i + 1] == 0, b[i + 2] == 1 {
                let z = i > 0 && b[i - 1] == 0 ? i - 1 : i
                let t = b[i + 3] & 0x1f
                if t == 7 || t == 8 || t == 9 || t == 6 { if inizioParametri < 0 { inizioParametri = z } }
                else if (t == 1 || t == 5) && b[i + 4] & 0x80 != 0 { inizi.append(inizioParametri >= 0 ? inizioParametri : z); inizioParametri = -1 }
                else if t == 1 || t == 5 { inizioParametri = -1 }
                i += 3
            } else { i += 1 }
        }
        guard inizi.count > 1 else { return print("nessun fotogramma in \(percorso)") }
        inizi.append(b.count)
        print("file: \(inizi.count - 1) fotogrammi a \(fps) fps")
        let th = Thread { [unowned self] in
            var prossimo = adesso()
            while true {
                for k in 0..<(inizi.count - 1) {
                    let pezzo = Array(b[inizi[k]..<inizi[k + 1]])
                    metti(pezzo, adesso())
                    cambia { $0.stato = .video; $0.byte += pezzo.count; $0.ricevuti += 1 }
                    prossimo += 1 / fps
                    let attesa = prossimo - adesso()
                    if attesa > 0 { Thread.sleep(forTimeInterval: attesa) }
                }
                coda.lock(); cercaSPS = true; coda.unlock()
            }
        }
        th.qualityOfService = .userInteractive; th.start()
        let de = Thread { [unowned self] in self.svuota() }
        de.qualityOfService = .userInteractive; de.stackSize = 4 << 20; de.start()
    }

    // MARK: coda verso la decodifica

    private func svuota() {
        while true {
            coda.lock()
            while pezzi.isEmpty { coda.wait() }
            let (d, s, t) = pezzi.removeFirst()
            inLavoro = t
            coda.unlock()
            autoreleasepool { consuma?(d, s, t) }
            coda.lock(); arretrato -= d.count; inLavoro = nil; coda.unlock()
        }
    }

    /// Inizio del primo SPS (H.264) o VPS (H.265), start code compreso (ricerca in C: veloce).
    private static func trovaSPS(_ d: [UInt8], hevc: Bool) -> Int? {
        let i = d.withUnsafeBufferPointer { iml_trova_parametri($0.baseAddress, Int32($0.count), hevc ? 1 : 0) }
        return i >= 0 ? Int(i) : nil
    }

    /// true = non buttare mai dati in coda (sorgente senza fotogrammi chiave ripetuti, es. Integra).
    var maiSaltare = false

    func metti(_ dati: [UInt8], _ t: Double) {
        coda.lock(); defer { coda.unlock() }
        let vecchio = t - (inLavoro ?? pezzi.first?.2 ?? t)
        maxRitardo = max(maxRitardo, vecchio)
        // Integra: il dump non ha altri fotogrammi chiave, quindi buttare dati rovina l'immagine finché non si ricollega.
        let tap = hevcCoda
        if (vecchio > (tap ? Self.maxAttesaTap : Self.maxAttesa) || arretrato > (tap ? Self.maxArretratoTap : Self.maxArretrato)) && !cercaSPS && !maiSaltare {
            arretrato -= pezzi.reduce(0) { $0 + $1.0.count }
            pezzi.removeAll()
            // IM-TAP: il decoder ha già i parametri; riparte subito e mostra dal prossimo fotogramma chiave.
            if hevcCoda && codecNoto { salto = true } else { cercaSPS = true }
            cambia { $0.salti += 1 }
        }
        var d = dati
        // Integra: cambiando risoluzione la O4 può passare da H.265 a H.264 (1080p100 → 4K, 21 dic 2026) e il dump nuovo
        // arriva sulla stessa USB senza ricollegarsi. Se compaiono i parametri dell'altro codec si riparte da lì.
        if maiSaltare && !cercaSPS && hevcCoda && codecNoto {
            var h: Int32 = 0
            let i = d.withUnsafeBufferPointer { iml_trova_flusso($0.baseAddress, Int32($0.count), &h) }
            if i >= 0 && (h != 0) != flussoH265 {
                arretrato -= pezzi.reduce(0) { $0 + $1.0.count }
                pezzi.removeAll(); cercaSPS = true
            }
        }
        if cercaSPS {
            if hevcCoda {
                // IM-TAP: a ogni collegamento il tap manda prima un'immagine grigia in H.264 Baseline
                // (SPS 67 42 …), poi il flusso del drone: H.264 High o H.265, secondo il tap (17 dic 2026
                // li abbiamo visti tutti e due). Il grigio si salta; il codec lo dice il flusso del drone.
                var h: Int32 = 0, da = 0, trovato = -1
                d.withUnsafeBufferPointer { p in
                    while da < p.count {
                        let i = Int(iml_trova_flusso(p.baseAddress! + da, Int32(p.count - da), &h))
                        if i < 0 { break }
                        let s = da + i + (p[da + i + 2] == 1 ? 3 : 4)    // inizio del NAL
                        if h == 0 && s + 1 < p.count && p[s + 1] == 66 { da = s + 2; continue }   // Baseline: il grigio
                        trovato = da + i; break
                    }
                }
                guard trovato >= 0 else { return }
                d = Array(d[trovato...])
                if flussoH265 != (h != 0) || !codecNoto {
                    flussoH265 = h != 0; codecNoto = true
                    let c = h != 0 ? "H.265" : "H.264"
                    FileHandle.standardError.write("IM-TAP: flusso \(c)\n".data(using: .utf8)!)
                    cambia { $0.codec = c }
                }
            } else {
                guard let i = Self.trovaSPS(d, hevc: false) else { return }
                d = Array(d[i...])
            }
            cercaSPS = false
            salto = true
        }
        pezzi.append((d, salto, t))
        salto = false
        arretrato += d.count
        coda.signal()
    }

    // MARK: rete

    /// Il Mac ha un indirizzo nella stessa rete /24 dei goggles?
    private func inRete() -> Bool {
        if ip.hasPrefix("127.") { return true }
        let prefisso = ip.split(separator: ".").prefix(3).joined(separator: ".") + "."
        var lista: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&lista) == 0 else { return false }
        defer { freeifaddrs(lista) }
        var p = lista
        while let i = p {
            if let a = i.pointee.ifa_addr, a.pointee.sa_family == UInt8(AF_INET) {
                let s = a.withMemoryRebound(to: sockaddr_in.self, capacity: 1) { String(cString: inet_ntoa($0.pointee.sin_addr)) }
                if s.hasPrefix(prefisso) { return true }
            }
            p = i.pointee.ifa_next
        }
        return false
    }

    private static func completa(_ p: [UInt8], _ sessione: UInt16) -> [UInt8] {
        var p = p
        p[2] = UInt8(sessione & 0xff); p[3] = UInt8(sessione >> 8)
        p[7] = p[0..<7].reduce(0, ^)
        return p
    }

    private static func u16(_ b: UnsafePointer<UInt8>, _ i: Int) -> UInt16 { UInt16(b[i]) | UInt16(b[i + 1]) << 8 }

    // Cavo USB-C: i goggles in "OTG Wired Connection to Computer" sono una scheda di rete (RNDIS)
    // che l'app guida da sola (usb.m). Sopra passa lo stesso protocollo UDP del Wi-Fi.
    private let usb = iml_usb_new()
    private var usbAperto = false
    var senzaUsb = false
    /// Auto: solo cavo. Il Wi-Fi dei goggles non si usa anche se il Mac ci è collegato (Ivan, 24 dic 2026).
    var soloCavo = false
    var scartiUsb: Int { Int(iml_usb_scartati(usb)) }

    private func ricevi() {
        let s = socket(AF_INET, SOCK_DGRAM, 0)
        for mb in [8, 6, 4, 2, 1] {
            var n = Int32(mb << 20)
            if setsockopt(s, SOL_SOCKET, SO_RCVBUF, &n, socklen_t(MemoryLayout<Int32>.size)) == 0 { break }
        }
        var tv = timeval(tv_sec: 0, tv_usec: 5000)
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var dest = sockaddr_in()
        dest.sin_family = sa_family_t(AF_INET)
        dest.sin_port = porta.bigEndian
        dest.sin_addr.s_addr = inet_addr(ip)

        func manda(_ p: [UInt8]) {      // se la rete è giù l'errore si ignora: si riprova
            if usbAperto { iml_usb_manda(usb, p, Int32(p.count)); return }
            _ = withUnsafePointer(to: &dest) {
                $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                    sendto(s, p, p.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
                }
            }
        }

        var sessione: UInt16 = 0
        var risposto = false
        var atteso: UInt16?
        var inAnticipo: [UInt16: (Double, [UInt8])] = [:]
        var inizio = Self.seme, fine = Self.seme
        var ultimoAvvio = 0.0, ultimoVideo = 0.0, ultimaConferma = 0.0, ultimoControllo = -10.0
        var sessioneDa = 0.0
        var rete = false

        func nuovaSessione(_ ora: Double) {
            sessione = UInt16.random(in: 0x1000...0xfff0) & 0xfff8
            risposto = false; atteso = nil; inAnticipo.removeAll()
            inizio = Self.seme; fine = Self.seme
            coda.lock(); cercaSPS = true; coda.unlock()
            manda(Self.completa(Self.avvio, sessione))
            ultimoAvvio = ora; ultimoVideo = ora; sessioneDa = ora
        }

        var buf = [UInt8](repeating: 0, count: 65536)
        while true {
            if imtap {      // IM-TAP attivo: il liveview DJI e il cavo restano chiusi
                if usbAperto { iml_usb_chiudi(usb); usbAperto = false }
                rete = false
                Thread.sleep(forTimeInterval: 0.3); continue
            }
            var ora = adesso()
            if ora - ultimoControllo > 1 {
                ultimoControllo = ora
                // il cavo ha la precedenza sul Wi-Fi
                if usbAperto && iml_usb_aperto(usb) == 0 {
                    iml_usb_chiudi(usb); usbAperto = false; rete = false
                    cambia { $0.erroreUsb = "cable unplugged" }
                    FileHandle.standardError.write("USB: cavo staccato\n".data(using: .utf8)!)
                }
                if !usbAperto && !senzaUsb && iml_usb_presente() != 0 {
                    if iml_usb_apri(usb) != 0 {
                        usbAperto = true; rete = false
                        cambia { $0.erroreUsb = "" }
                        FileHandle.standardError.write("USB: goggles aperti col cavo\n".data(using: .utf8)!)
                    } else {
                        let e = String(cString: iml_usb_errore(usb))
                        if e != statistiche.erroreUsb { FileHandle.standardError.write("USB: \(e)\n".data(using: .utf8)!) }
                        cambia { $0.erroreUsb = e }
                    }
                }
                let c = usbAperto || (!soloCavo && inRete())
                cambia { $0.via = usbAperto ? .usb : .wifi }
                if c && !rete { rete = true; nuovaSessione(ora) }
                rete = c
                if !c { cambia { $0.stato = .senzaRete; $0.pronto = false } }
            }
            if !rete { Thread.sleep(forTimeInterval: 0.2); continue }

            // Video fermo da 2 s, oppure nessun video da 10 s nonostante gli avvii: sessione nuova.
            if atteso != nil && ora - ultimoVideo > 2 {
                nuovaSessione(ora)
                cambia { $0.stato = .attesa }
            } else if atteso == nil && ora - sessioneDa > 10 {
                let muto = risposto
                nuovaSessione(ora)
                cambia { $0.stato = muto ? .muto : .attesa }
            } else if atteso == nil && statistiche.stato == .senzaRete {
                cambia { $0.stato = .attesa }
            }

            let n = usbAperto ? Int(iml_usb_ricevi(usb, &buf, Int32(buf.count), 5)) : recv(s, &buf, buf.count, 0)
            ora = adesso()
            if n >= 8 {
                buf.withUnsafeBufferPointer { b in
                    let p = b.baseAddress!
                    var x: UInt8 = 0
                    for i in 0..<7 { x ^= p[i] }
                    guard Int(Self.u16(p, 0) & 0x7fff) == n, x == p[7],
                          p[6] == 0 || Self.u16(p, 2) == sessione || !risposto else { return }
                    if p[6] == 0 {
                        if !risposto { cambia { $0.pronto = true } }
                        risposto = true
                    } else if p[6] == 2 && n > 0x14 {
                        let seq = Self.u16(p, 4) & 0xfff8       // bit bassi = ritrasmissione
                        if atteso == nil { atteso = seq }
                        if seq &- atteso! < 0x8000 && inAnticipo[seq] == nil {
                            inAnticipo[seq] = (ora, Array(b[0x14..<n]))
                            if seq &- fine < 0x8000 { fine = seq }
                        }
                    }
                }
            }
            while let a = atteso, !inAnticipo.isEmpty {
                if let (t, d) = inAnticipo.removeValue(forKey: a) {
                    metti(d, t)
                    inizio = a; ultimoVideo = ora
                    atteso = a &+ 8
                    cambia { $0.stato = .video; $0.byte += d.count; $0.ricevuti += 1 }
                } else if ora - inAnticipo.values.map({ $0.0 }).min()! > Self.attesaBuco {
                    atteso = a &+ 8
                    cambia { $0.persi += 1 }
                } else { break }
            }
            if ora - ultimaConferma >= 0.025 {
                var c = Self.conferma
                c[8] = UInt8(inizio & 0xff); c[9] = UInt8(inizio >> 8)
                c[10] = UInt8(fine & 0xff); c[11] = UInt8(fine >> 8)
                manda(Self.completa(c, sessione))
                ultimaConferma = ora
            }
            if atteso == nil && ora - ultimoAvvio > 1 {
                manda(Self.completa(Self.avvio, sessione))
                ultimoAvvio = ora
            }
        }
    }

    // MARK: IM-TAP (TCP, H.264 o H.265)

    private func riceviImtap() {
        var adbProvato = -10.0
        var buf = [UInt8](repeating: 0, count: 256 << 10)
        while true {
            guard imtap else { Thread.sleep(forTimeInterval: 0.3); continue }
            if let u = demo { leggiDemo(u); continue }
            let a = imtapIndirizzo
            if a.hasPrefix(SorgenteIntegra.indirizzo) { leggiIntegra(); continue }   // Integra: dump del decoder letto via adb
            let parti = a.split(separator: ":")
            let host = parti.first.map(String.init) ?? "127.0.0.1"
            let porta = parti.count > 1 ? UInt16(parti[1]) ?? 5901 : 5901
            let s = Self.collega(host, porta)
            if s < 0 {
                cambia { $0.stato = .senzaRete; $0.erroreUsb = "IM-TAP: no stream on \(host):\(porta)"; $0.pronto = false }
                // goggles sul cavo: il flusso arriva attraverso adb (adb forward tcp:5901 tcp:5901)
                if host.hasPrefix("127.") && adesso() - adbProvato > 5 { adbProvato = adesso(); Self.adbForward(porta) }
                Thread.sleep(forTimeInterval: 1); continue
            }
            FileHandle.standardError.write("IM-TAP: collegato a \(host):\(porta)\n".data(using: .utf8)!)
            cambia { $0.stato = .attesa; $0.erroreUsb = "" }
            coda.lock(); cercaSPS = true; coda.unlock()
            // I pezzi TCP vanno così come sono al decoder: è il parser di libavcodec (in C) a
            // ricomporre i fotogrammi. Tagliarli qui in Swift era troppo lento.
            var ultimoDato = adesso(), datiQui = 0, chiesto = false, chiuso = false
            _ = prendiRicollega()
            while imtap && imtapIndirizzo == a && demo == nil {
                if prendiRicollega() { chiesto = true; break }
                let n = recv(s, &buf, buf.count, 0)
                let ora = adesso()
                if n > 0 {
                    // Appena ricollegati il flusso riparte a metà: i G3 non mandano fotogrammi interi e l'immagine si rifà a
                    // strisce in ~1,3 s. Intanto non si mostrano i quadretti (visti da Ivan, 24 dic 2026).
                    if datiQui == 0 && host.hasPrefix("127.") { nascondiPer(SorgenteIntegra.ricostruzione) }
                    metti(Array(buf[0..<n]), ora); ultimoDato = ora; datiQui += n
                    cambia { $0.stato = .video; $0.pronto = true; $0.byte += n; $0.ricevuti += 1 }
                } else if n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || ora - ultimoDato > 20 {
                    chiuso = ora - ultimoDato <= 20
                    break    // chiuso, errore o niente dati da 20 s: si ricollega
                } else if ora - ultimoDato > 3 && statistiche.stato == .video {
                    // O4 spenta: si aspetta SENZA ricollegarsi. A ogni collegamento lo streamer dei G3 spegne e riaccende
                    // la modalità video dei goggles (test_binder), e prima succedeva ogni 3,5 s. (24 dic 2026)
                    cambia { $0.stato = .attesa }
                } else if datiQui == 0 && ora - ultimoDato > 15 && !statistiche.pronto {
                    // Lo streamer tiene aperto ma tace: con la O4 spenta non si accorge che il collegamento di prima
                    // è finito e ci serve solo al primo fotogramma. Accendere la O4 è proprio quello che lo sblocca.
                    cambia { $0.pronto = true }
                }
            }
            if chiuso { cambia { $0.pronto = false } }
            close(s)
            FileHandle.standardError.write((chiesto ? "IM-TAP: ricollego per un fotogramma chiave\n" : "IM-TAP: scollegato\n").data(using: .utf8)!)
            if chiesto { continue }
            // Cavo staccato e riattaccato: il vecchio "adb forward" può restare in ascolto sul Mac ma
            // non portare più ai goggles (si collega e si chiude subito, zero byte). Lo si rifà.
            if datiQui == 0 && host.hasPrefix("127.") && adesso() - adbProvato > 3 {
                adbProvato = adesso(); Self.adbForward(porta, rifai: true)
            }
            Thread.sleep(forTimeInterval: 0.5)
        }
    }

    /// Video DVR in ciclo: i campioni dell'mp4 (lunghezza + NAL) diventano Annex-B, con i parametri
    /// (VPS/SPS/PPS) davanti a ogni fotogramma chiave, e vanno in coda al ritmo del file.
    private func leggiDemo(_ u: URL) {
        let asset = AVURLAsset(url: u)
        func errore(_ e: String) {
            cambia { $0.stato = .senzaRete; $0.erroreUsb = e }
            while demo == u { Thread.sleep(forTimeInterval: 0.3) }
        }
        guard let tr = asset.tracks(withMediaType: .video).first,
              let fd = tr.formatDescriptions.first.map({ $0 as! CMFormatDescription }) else { return errore("No video track in \(u.lastPathComponent)") }
        let hevc = CMFormatDescriptionGetMediaSubType(fd) == kCMVideoCodecType_HEVC
        guard hevc || CMFormatDescriptionGetMediaSubType(fd) == kCMVideoCodecType_H264 else { return errore("\(u.lastPathComponent) is not H.264 or H.265") }
        let fps = tr.nominalFrameRate > 1 ? Double(tr.nominalFrameRate) : 30
        var n = 0, lungo: Int32 = 4
        func parametro(_ i: Int, _ p: UnsafeMutablePointer<UnsafePointer<UInt8>?>?, _ z: UnsafeMutablePointer<Int>?, _ c: UnsafeMutablePointer<Int>?, _ l: UnsafeMutablePointer<Int32>?) -> OSStatus {
            hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(fd, parameterSetIndex: i, parameterSetPointerOut: p, parameterSetSizeOut: z, parameterSetCountOut: c, nalUnitHeaderLengthOut: l)
                 : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fd, parameterSetIndex: i, parameterSetPointerOut: p, parameterSetSizeOut: z, parameterSetCountOut: c, nalUnitHeaderLengthOut: l)
        }
        _ = parametro(0, nil, nil, &n, &lungo)
        var param: [UInt8] = []
        for i in 0..<n {
            var p: UnsafePointer<UInt8>?, z = 0
            if parametro(i, &p, &z, nil, nil) == noErr, let p = p { param += [0, 0, 0, 1] + Array(UnsafeBufferPointer(start: p, count: z)) }
        }
        let L = Int(lungo)
        FileHandle.standardError.write("DEMO: \(u.lastPathComponent) \(hevc ? "H.265" : "H.264") \(fps) fps\n".data(using: .utf8)!)
        var prossimo = adesso()
        while demo == u {
            guard let r = try? AVAssetReader(asset: asset) else { return errore("Can't read \(u.lastPathComponent)") }
            let o = AVAssetReaderTrackOutput(track: tr, outputSettings: nil)
            o.alwaysCopiesSampleData = false
            r.add(o)
            guard r.startReading() else { return errore("Can't read \(u.lastPathComponent)") }
            coda.lock(); cercaSPS = true; coda.unlock()          // a ogni giro si riparte da un fotogramma chiave
            var primo = true, letti = 0
            while demo == u, let sb = o.copyNextSampleBuffer() {
                guard let bb = CMSampleBufferGetDataBuffer(sb) else { continue }
                let tot = CMBlockBufferGetDataLength(bb)
                var raw = [UInt8](repeating: 0, count: tot)
                guard CMBlockBufferCopyDataBytes(bb, atOffset: 0, dataLength: tot, destination: &raw) == noErr else { continue }
                let att = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: false) as? [[CFString: Any]]
                let chiave = !((att?.first?[kCMSampleAttachmentKey_NotSync] as? Bool) ?? false)
                var au: [UInt8] = chiave || primo ? param : []
                primo = false
                var i = 0
                while i + L <= tot {
                    var k = 0
                    for j in 0..<L { k = k << 8 | Int(raw[i + j]) }
                    i += L
                    guard k > 0, i + k <= tot else { break }
                    au += [0, 0, 0, 1]; au += raw[i..<(i + k)]; i += k
                }
                metti(au, adesso()); letti += 1
                cambia { $0.stato = .video; $0.byte += au.count; $0.ricevuti += 1 }
                prossimo += 1 / fps
                let attesa = prossimo - adesso()
                if attesa > 0 { Thread.sleep(forTimeInterval: attesa) } else if attesa < -0.5 { prossimo = adesso() }
            }
            r.cancelReading()
            if letti == 0 { return errore("No frames in \(u.lastPathComponent)") }
        }
    }

    /// Connessione TCP con attesa massima di 2 s. -1 se non risponde.
    private static func collega(_ host: String, _ porta: UInt16) -> Int32 {
        let s = socket(AF_INET, SOCK_STREAM, 0)
        guard s >= 0 else { return -1 }
        var a = sockaddr_in()
        a.sin_family = sa_family_t(AF_INET); a.sin_port = porta.bigEndian; a.sin_addr.s_addr = inet_addr(host)
        let fl = fcntl(s, F_GETFL, 0); _ = fcntl(s, F_SETFL, fl | O_NONBLOCK)
        let r = withUnsafePointer(to: &a) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(s, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
        if r != 0 {
            guard errno == EINPROGRESS else { close(s); return -1 }
            var p = pollfd(fd: s, events: Int16(POLLOUT), revents: 0)
            var e: Int32 = 0; var l = socklen_t(MemoryLayout<Int32>.size)
            guard poll(&p, 1, 2000) == 1, getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &l) == 0, e == 0 else { close(s); return -1 }
        }
        _ = fcntl(s, F_SETFL, fl)
        var tv = timeval(tv_sec: 0, tv_usec: 500_000)
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var uno: Int32 = 1
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &uno, socklen_t(MemoryLayout<Int32>.size))
        var mb = Int32(4 << 20)
        setsockopt(s, SOL_SOCKET, SO_RCVBUF, &mb, socklen_t(MemoryLayout<Int32>.size))
        return s
    }

    /// "adb forward tcp:P tcp:P" se adb è installato (Homebrew o Android SDK). Non cambia niente sui goggles.
    static func adbForward(_ porta: UInt16, rifai: Bool = false) {
        let percorsi = ["/opt/homebrew/bin/adb", "/usr/local/bin/adb", NSHomeDirectory() + "/Library/Android/sdk/platform-tools/adb"]
        guard let adb = percorsi.first(where: { FileManager.default.isExecutableFile(atPath: $0) }) else { return }
        if rifai { esegui(adb, ["forward", "--remove", "tcp:\(porta)"]) }
        esegui(adb, ["forward", "tcp:\(porta)", "tcp:\(porta)"])
    }

    private static func esegui(_ adb: String, _ argomenti: [String]) {
        let p = Process()
        p.executableURL = URL(fileURLWithPath: adb)
        p.arguments = argomenti
        p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice
        try? p.run()
        let fine = adesso() + 5
        while p.isRunning && adesso() < fine { Thread.sleep(forTimeInterval: 0.1) }
        if p.isRunning { p.terminate() }
    }
}
