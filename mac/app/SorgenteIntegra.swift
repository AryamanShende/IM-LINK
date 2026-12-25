import Foundation
import IOKit

// Sorgente DJI Goggles Integra (privata, flag INTEGRA, 20 dic 2026): video dell'Integra con la mod IM-TAP già
// installata dall'utente (root), sul cavo USB-C. Il decoder VC8000D dei goggles scrive il flusso del link in
// /blackbox/codec_debug_hub/vc8000d_*/dump_N/stream_*.bin quando esiste il file "enable_dump".
// Scelta di Ivan (20 dic, strada B): IM-LINK crea da sola il flag quando si sceglie INTEGRA e lo cancella quando
// si cambia sorgente. Per il resto legge e basta (adb exec-out). Comandi e parametri dal recap e dal lettore del
// progetto IM-TAP (dump_reader.py, dump_poll.sh); SPS/PPS uguali a quelli visti nel flusso vero il 20 dic.
enum SorgenteIntegra {
    static let voce = "INTEGRA · IM-TAP"
    static let aiuto = "DJI Goggles Integra with the IM-TAP mod (root) you installed yourself, on a USB-A to USB-C cable (USB-C to USB-C does not work). IM-LINK turns on the goggles' video dump through adb, deletes old closed dumps so the memory doesn't fill up, and reads it; it turns it off when you change source. Keep the O4 at 30 Mbit/s or less (adb tops out at about 30 Mbit/s). H.264 modes only."
    static let nome = "INTEGRA"
    static let indirizzo = "integra:adb"          // valore interno al posto di IP:PORTA
    // Tasto "Disconnect goggles" (idea di Ivan, 21 dic 2026): si resta su INTEGRA ma i goggles tornano di serie,
    // così si può staccare il cavo senza lasciare IM-TAP acceso. Si legge e si scrive dal thread principale.
    static let indirizzoScollegata = "integra:off"
    static var scollegata = false
    static let sicura = "SAFE"
    static let ricostruzione = 1.5                // s: refresh a strisce del flusso H.264 (~1,3 s), con margine
    static let cartella = "/blackbox/codec_debug_hub"
    static let dump = cartella + "/vc8000d_*/dump_*/stream_*.bin"
    /// Il flag vero sta in RAM (enable_dump è un collegamento, come fa IM-TAP): se i goggles si spengono senza stop,
    /// al riavvio il dump resta spento e non riempie /blackbox (21 dic 2026).
    static let flagInRam = "/tmp/imtap_enable_dump"
    /// SPS/PPS H.264 1440x1080 (il dump non li contiene): dal recap IM-TAP, uguali al flusso ricevuto il 20 dic.
    static let parametri: [UInt8] = [0, 0, 0, 1, 0x67, 0x64, 0x00, 0x32, 0xac, 0x4d, 0x00, 0xb4, 0x04, 0x4f, 0xcb, 0x35, 0x01, 0x01, 0x01, 0x40,
                                     0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x1e, 0x03, 0xc7, 0x0c, 0xa8,
                                     0, 0, 0, 1, 0x68, 0xee, 0x3c, 0xb0]

    /// Lettura a blocchi (poll 50 ms, come dump_poll.sh di IM-TAP). Ogni dump comincia con SPS/PPS e un IDR, poi solo
    /// fotogrammi P: agganciandosi a metà i blocchi sbagliati restano. Quindi: un dump appena nato (< 1 MB, ~0,3 s) si legge
    /// dall'inizio, e quando la O4 si ricollega (dump nuovo) si passa subito all'inizio del nuovo, nello stesso flusso.
    static let script =
        "IMLINK_INTEGRA=1; G='\(dump)'; P=$(ls -t $G 2>/dev/null | head -1); off=$(stat -c %s \"$P\" 2>/dev/null || echo 0); [ \"$off\" -lt 1048576 ] && off=0; " +
        "while true; do N=$(ls -t $G 2>/dev/null | head -1); if [ -n \"$N\" ] && [ \"$N\" != \"$P\" ]; then P=$N; off=0; fi; " +
        "sz=$(stat -c %s \"$P\" 2>/dev/null || echo 0); " +
        "if [ \"$sz\" -gt \"$off\" ]; then dd if=\"$P\" bs=1048576 skip=$((off / 1048576)) 2>/dev/null | tail -c +$((off % 1048576 + 1)) 2>/dev/null | head -c $((sz - off)) 2>/dev/null; off=$sz; fi; " +
        "sleep 0.05; done"

    static func haParametri(_ d: [UInt8]) -> Bool {
        var h: Int32 = 0
        return d.withUnsafeBufferPointer { iml_trova_flusso($0.baseAddress, Int32($0.count), &h) } >= 0
    }
    /// H.265 riconosciuto dalle intestazioni dei NAL (AUD/SEI/slice H.265 hanno il secondo byte = 1).
    static func sembraH265(_ d: [UInt8]) -> Bool {
        var h265 = 0, h264 = 0, i = 0
        while i + 4 < d.count && h265 + h264 < 200 {
            if d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1 {
                let a = d[i + 3], b = d[i + 4]
                if b == 1 && [0x02, 0x26, 0x28, 0x2a, 0x46, 0x4e, 0x50].contains(a) { h265 += 1 }
                else if [0x01, 0x06, 0x09, 0x21, 0x25, 0x41, 0x45, 0x61, 0x65].contains(a) { h264 += 1 }
                i += 3
            } else { i += 1 }
        }
        return h265 > h264 * 2 && h265 >= 5
    }
}

/// Comandi adb per l'Integra.
final class AdbIntegra {
    let adb: String
    init?() {
        let percorsi = ["/opt/homebrew/bin/adb", "/usr/local/bin/adb", NSHomeDirectory() + "/Library/Android/sdk/platform-tools/adb"]
        guard let a = percorsi.first(where: { FileManager.default.isExecutableFile(atPath: $0) }) else { return nil }
        adb = a
    }
    static func registro(_ s: String) { FileHandle.standardError.write("INTEGRA: \(s)\n".data(using: .utf8)!) }

    @discardableResult func sh(_ cmd: String, _ secondi: Double = 6) -> String {
        let p = Process(), o = Pipe()
        p.executableURL = URL(fileURLWithPath: adb); p.arguments = ["shell", cmd]
        p.standardOutput = o; p.standardError = o
        guard (try? p.run()) != nil else { return "" }
        let fine = Date().addingTimeInterval(secondi)
        while p.isRunning && Date() < fine { Thread.sleep(forTimeInterval: 0.05) }
        if p.isRunning { p.terminate() }
        return (String(data: o.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
    }

    /// Cancella le cartelle di dump chiuse (vc8000d_*, E3T_VENC_*): quelle che in 2 s non crescono.
    /// Mai quella in scrittura: IM-TAP ha visto che cancellare il dump in uso lo blocca. Scelta di Ivan, 20 dic 2026.
    func pulisci() {
        let d = SorgenteIntegra.cartella
        // Dimensione scritta, non spazio occupato: dump_ffs libera i pezzi già mandati (PUNCH_HOLE), quindi lo spazio
        // del dump in uso resta quasi fermo e potrebbe sembrare un dump chiuso (21 dic 2026).
        let r = sh("m() { echo \"$(du -sk \"$1\" | cut -f1)$(stat -c _%s \"$1\"/* \"$1\"/*/* 2>/dev/null | tr -d '\\n')\"; }; " +
                   "P=''; for d in \(d)/vc8000d_* \(d)/E3T_VENC_*; do [ -d \"$d\" ] && P=\"$P $d:$(m \"$d\")\"; done; sleep 2; n=0; " +
                   "for x in $P; do d=${x%:*}; s=${x##*:}; [ \"$(m \"$d\")\" = \"$s\" ] && rm -rf \"$d\" && n=$((n + 1)); done; echo \"cancellate $n\"", 30)
        Self.registro("dump vecchi: \(r)")
    }

    /// Goggles DJI sul cavo, riconosciuti dall'ID USB (non serve adb).
    /// I Goggles N3 hanno lo stesso ID dei G3 (2ca3:0020) e lo stesso seriale: li distingue solo il nome USB
    /// ("…Goggles_N3…", verificato dalla sessione N3 il 22 dic 2026). `n3` vero solo se c'è un N3; `g3` vero per G3 e N3.
    static func collegati() -> (integra: Bool, g3: Bool, n3: Bool) {
        var it: io_iterator_t = 0, r = (integra: false, g3: false, n3: false)
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it) == KERN_SUCCESS else { return r }
        defer { IOObjectRelease(it) }
        func n(_ s: io_service_t, _ k: String) -> Int { (IORegistryEntryCreateCFProperty(s, k as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() as? NSNumber)?.intValue ?? -1 }
        while case let s = IOIteratorNext(it), s != 0 {
            if n(s, "idVendor") == 0x2CA3 { let p = n(s, "idProduct"); if p == 0x21 { r.integra = true } else if p == 0x20 {
                r.g3 = true
                let nome = ["USB Product Name", "kUSBProductString"].lazy.compactMap { IORegistryEntryCreateCFProperty(s, $0 as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() as? String }.first ?? ""
                if nome.uppercased().contains("GOGGLES_N3") { r.n3 = true }    // "Goggles_N3 -<seriale>": non solo "N3", che potrebbe stare nel seriale di un G3
            } }
            IOObjectRelease(s)
        }
        return r
    }
    /// Come collegati(), ma rifatto al massimo ogni 2 s: lo legge l'OSD a ogni giro.
    static func collegatiRecenti() -> (integra: Bool, g3: Bool, n3: Bool) {
        let ora = Date()
        if ora.timeIntervalSince(ultimoControllo.quando) > 2 { ultimoControllo = (ora, collegati()) }
        return ultimoControllo.stato
    }
    private static var ultimoControllo: (quando: Date, stato: (integra: Bool, g3: Bool, n3: Bool)) = (.distantPast, (false, false, false))

    /// Crea il flag del dump; "" se va, altrimenti il motivo.
    func accendi() -> String {
        // Solo sugli Integra (2ca3:0021). I G3 (2ca3:0020; gli N3 dovrebbero avere lo stesso ID) hanno la stessa cartella
        // dei dump: col flag acceso riempirebbero la memoria, e pulisci() cancellerebbe cose loro (21 dic 2026).
        let c = Self.collegati()
        if c.g3 && c.integra { return "INTEGRA: two goggles are connected. Unplug the ones you are not using." }
        if c.g3 { return "INTEGRA: the goggles on the cable are not an Integra. Choose G3 / N3 · IM-TAP, or plug in the Integra." }
        _ = sh("true")    // la prima chiamata può solo avviare il server adb
        // Dopo un riavvio i goggles sono in SELinux enforcing: il flag darebbe "Permission denied" (21 dic 2026).
        // Lo script di IM-TAP va quindi lanciato prima del flag, non solo in imtapAvvia().
        _ = sh("[ -f \(Self.imtapPermissive) ] && sh \(Self.imtapPermissive); true")
        let r = sh("[ -d \(SorgenteIntegra.cartella) ] || echo nodir; ln -sf \(SorgenteIntegra.flagInRam) \(SorgenteIntegra.cartella)/enable_dump 2>/dev/null && touch \(SorgenteIntegra.flagInRam) && echo ok || echo negato")
        if r.contains("ok") {
            Self.registro("flag del dump acceso")
            Self.lucchetto.lock(); Self.acceso = self.adb
            if !Self.registrato { Self.registrato = true; atexit { AdbIntegra.spegniAllUscita() } }
            Self.lucchetto.unlock()
            return ""
        }
        // anche gli errori di adb stesso ("no devices", "offline"…) vogliono dire goggles non collegati, non root mancante
        if r.isEmpty || r.contains("no devices") || r.contains("offline") || r.contains("not found") || r.contains("unauthorized") || r.contains("error: closed") {
            return "INTEGRA: the goggles don't answer on adb. Check that they are on and the USB-A to USB-C cable is in the Mac (USB-C to USB-C does not work)."
        }
        if r.contains("nodir") { return "INTEGRA: these goggles have no video dump folder (are they an Integra with IM-TAP?)." }
        return "INTEGRA: can't turn on the video dump (IM-TAP root needed)."
    }
    // USB veloce IM-TAP avviata dal Mac (21 dic 2026, d'accordo con IM-TAP): sui goggles non parte niente da solo.
    // IM-LINK lancia lo script già installato dall'utente quando si sceglie INTEGRA e lo ferma quando si cambia
    // sorgente o si chiude. Staccato dalla shell adb (fuori dal cgroup per-shell + setsid), come indicato da IM-TAP.
    static let imtapScript = "/data/local/tmp/imtap_fastusb.sh"
    static let imtapPermissive = "/blackbox/halo/imtap_permissive.sh"
    /// true se sui goggles c'è la USB veloce IM-TAP (script installato).
    func imtapInstallato() -> Bool { sh("[ -f \(Self.imtapScript) ] && echo si").contains("si") }
    /// true se dump_ffs gira già (avviato prima: non si rilancia).
    func imtapAttivo() -> Bool { !sh("pidof dump_ffs").isEmpty }
    /// Avvia la USB veloce IM-TAP. I goggles ricollegano la USB (adb sparisce per qualche secondo).
    func imtapAvvia() {
        sh("[ -f \(Self.imtapPermissive) ] && sh \(Self.imtapPermissive); echo $$ > /acct/uid_0/cgroup.procs 2>/dev/null; " +
           "setsid nohup sh \(Self.imtapScript) </dev/null >/dev/null 2>&1 & sleep 1", 8)
        Self.lucchetto.lock(); Self.imtapNostro = adb; Self.lucchetto.unlock()
        Self.registro("USB veloce IM-TAP avviata")
    }
    /// Ferma la USB veloce IM-TAP (solo se l'ha avviata IM-LINK): i goggles tornano HaloOS di serie.
    func imtapFerma() {
        Self.lucchetto.lock(); let n = Self.imtapNostro != nil; Self.imtapNostro = nil; Self.lucchetto.unlock()
        guard n else { return }
        sh(Self.comandoStop, 8); Self.registro("USB veloce IM-TAP fermata")
    }
    static let comandoStop = "echo $$ > /acct/uid_0/cgroup.procs 2>/dev/null; setsid nohup sh \(imtapScript) stop </dev/null >/dev/null 2>&1 & sleep 1"
    private static var imtapNostro: String?
    /// Chiude i lettori di IM-LINK rimasti sui goggles (adb exec-out non li ferma quando il Mac chiude la lettura).
    /// Solo i nostri: riconosciuti dall'etichetta IMLINK_INTEGRA nello script.
    func chiudiLettori() { sh("pkill -f 'IMLINK_[I]NTEGRA' 2>/dev/null; true") }
    func spegni() {
        chiudiLettori()
        sh("rm -f \(SorgenteIntegra.cartella)/enable_dump"); Self.registro("flag del dump spento")
        Self.lucchetto.lock(); Self.acceso = nil; Self.lucchetto.unlock()
    }
    // Chiudendo IM-LINK (anche con exit) il flag si spegne: altrimenti il dump riempirebbe /blackbox.
    private static let lucchetto = NSLock()
    private static var acceso: String?, registrato = false
    static func spegniAllUscita() {
        lucchetto.lock(); let a = acceso ?? imtapNostro; let imtap = imtapNostro != nil; acceso = nil; imtapNostro = nil; lucchetto.unlock()
        guard let adb = a else { return }
        let p = Process(); p.executableURL = URL(fileURLWithPath: adb)
        p.arguments = ["shell", "pkill -f 'IMLINK_[I]NTEGRA' 2>/dev/null; rm -f \(SorgenteIntegra.cartella)/enable_dump" + (imtap ? "; " + comandoStop : "")]
        p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice
        guard (try? p.run()) != nil else { return }
        let fine = Date().addingTimeInterval(3)
        while p.isRunning && Date() < fine { Thread.sleep(forTimeInterval: 0.05) }
        registro("flag del dump spento (uscita)")
    }
    /// Parametri del video (H.264: SPS/PPS; H.265: VPS/SPS/PPS) letti dall'inizio del dump stesso:
    /// ogni dump comincia con loro. A 100 fps la O4 manda H.265 (visto il 20 dic 2026). nil = non letti.
    func intestazione(_ f: String) -> (hevc: Bool, parametri: [UInt8])? {
        let p = Process(), o = Pipe()
        p.executableURL = URL(fileURLWithPath: adb); p.arguments = ["exec-out", "head -c 65536 '\(f)'"]
        p.standardOutput = o; p.standardError = FileHandle.nullDevice
        guard (try? p.run()) != nil else { return nil }
        let d = [UInt8](o.fileHandleForReading.readDataToEndOfFile()); p.waitUntilExit()
        // inizi dei NAL (dopo 00 00 01)
        var inizi: [Int] = [], i = 0
        while i + 3 < d.count { if d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1 { inizi.append(i + 3); i += 3 } else { i += 1 } }
        guard let primo = inizi.first else { return nil }
        let hevc = d[primo] == 0x40            // H.265 VPS; H.264 comincia con l'SPS 0x67
        var out: [UInt8] = []
        for (k, s) in inizi.enumerated() {
            let t = hevc ? Int(d[s] >> 1) & 0x3f : Int(d[s]) & 0x1f
            let par = hevc ? (32...34).contains(t) : (t == 7 || t == 8)
            if !par { if out.isEmpty { continue } else { break } }
            var fine = k + 1 < inizi.count ? inizi[k + 1] - 3 : d.count
            if fine > s && d[fine - 1] == 0 { fine -= 1 }      // start code a 4 byte
            out += [0, 0, 0, 1] + d[s..<fine]
        }
        return out.isEmpty ? nil : (hevc, out)
    }
    func ultimo() -> String { sh("ls -t \(SorgenteIntegra.dump) 2>/dev/null | head -1").components(separatedBy: .newlines).first ?? "" }
    /// Quanto cresce il dump (Mbit/s) in 2 s: oltre ~30 adb non ce la fa e il ritardo aumenta.
    func crescita() -> Int {
        let r = sh("F=$(ls -t \(SorgenteIntegra.dump) 2>/dev/null | head -1); a=$(stat -c %s \"$F\"); sleep 2; b=$(stat -c %s \"$F\"); echo $(( (b - a) * 4 / 1000000 ))", 8)
        return Int(r) ?? 0
    }
    /// MB liberi in /blackbox (-1 se non si sa).
    func liberi() -> Int {
        let r = sh("df -k /blackbox 2>/dev/null | tail -1").split(separator: " ")   // toybox: niente -m
        return r.count >= 4 ? (Int(r[3]).map { $0 / 1024 } ?? -1) : -1
    }
}

/// Avviso da mostrare sopra il video (bitrate troppo alto, spazio quasi finito); "" = niente.
enum AvvisoIntegra {
    private static let l = NSLock(); private static var t = ""
    static var testo: String { get { l.lock(); defer { l.unlock() }; return t } set { l.lock(); t = newValue; l.unlock() } }
    // Il controllo dura qualche secondo in un altro thread: se intanto si è passati da adb alla USB veloce
    // (o a un'altra sorgente) il suo avviso è vecchio e non va mostrato.
    private static var n = 0
    static var turno: Int { l.lock(); defer { l.unlock() }; return n }
    static func azzera() { l.lock(); t = ""; n += 1; o4 = nil; l.unlock() }
    // Risoluzione e fps impostati sulla O4 (il video che arriva è sempre 1440x1080). I goggles li scrivono nel loro log
    // circa una volta al minuto. Codici visti il 21 dic 2026 coi cambi di Ivan: 98/10 = 1080p100, 98/7 = 1080p120
    // (arriva a 60), 95/5 = 2.7K50, 103/6 = 4K60. Gli altri non si mostrano: si scrivono solo nel registro.
    private static var o4: (Int, Int)?
    private static let risoluzioni = [98: "1080p", 95: "2.7K", 103: "4K"]
    private static let velocita: [Int: (scritta: Int, arriva: Int)] = [5: (50, 50), 6: (60, 60), 7: (120, 60), 10: (100, 100)]
    static func leggiO4(_ adb: AdbIntegra, _ turno: Int) {
        let r = adb.sh("tail -c 3000000 /blackbox/system/system.log 2>/dev/null | grep -aoE 'get_video_(resolution|frame_rate)[(][0-9]+' | tail -2", 5)
        func numero(_ nome: String) -> Int? { r.components(separatedBy: .newlines).last { $0.contains(nome) }.flatMap { Int($0.filter { $0.isNumber }) } }
        guard let a = numero("resolution"), let b = numero("frame_rate") else { return }
        l.lock()
        let nuovo = turno == n && (o4 == nil || o4! != (a, b))
        if turno == n { o4 = (a, b) }
        l.unlock()
        if nuovo { AdbIntegra.registro("O4 impostata: codici \(a)/\(b)") }
    }
    /// "O4 4K60" se i codici sono noti e tornano con gli fps in arrivo; "" altrimenti (es. appena cambiata).
    static func impostazioneO4(_ fps: Double) -> String {
        l.lock(); defer { l.unlock() }
        guard let (a, b) = o4, let ris = risoluzioni[a], let v = velocita[b], abs(fps - Double(v.arriva)) < 6 else { return "" }
        return "O4 \(ris)\(v.scritta)"
    }
    static func metti(_ s: String, _ turno: Int) { l.lock(); if turno == n { t = s }; l.unlock() }
}

extension Ricevitore {
    /// Aspetta che i goggles siano tornati di serie (lo stop è già partito uscendo da leggiIntegra) e lo dice.
    /// Se IM-TAP gira ancora, perché avviata da un altro programma o rimasta accesa, la ferma: l'ha chiesto l'utente.
    func scollegaIntegra(_ a: String) {
        func ancora() -> Bool { imtap && imtapIndirizzo == a && demo == nil }
        cambia { $0.stato = .senzaRete; $0.erroreUsb = "Stopping IM-TAP on the goggles…" }
        var esito = "The goggles don't answer. If you already unplugged the cable, restart the goggles: they start clean."
        if let adb = AdbIntegra() {
            let inizio = adesso(); var fermata = false, buone = 0
            while ancora() && adesso() - inizio < 30 {
                Thread.sleep(forTimeInterval: 1)
                let r = adb.sh("ps -A -o ARGS | grep -q 'imtap_[f]astusb.sh stop' && echo ferma; pidof dump_ffs >/dev/null && echo viva; " +
                               "[ -L \(SorgenteIntegra.cartella)/enable_dump ] && echo flag; cat /sys/class/udc/*/state; echo fine", 4)
                guard r.contains("fine") else { buone = 0; continue }      // la USB si sta ricollegando
                if (r.contains("viva") || r.contains("flag")) && !r.contains("ferma") {
                    if !fermata && adesso() - inizio > 5 { fermata = true; adb.sh(AdbIntegra.comandoStop, 8) }
                    buone = 0; continue
                }
                buone = !r.contains("ferma") && r.contains("configured") ? buone + 1 : 0
                if buone >= 3 { esito = SorgenteIntegra.sicura; break }
            }
        }
        guard ancora() else { return }
        AdbIntegra.registro("scollegata: " + esito)
        cambia { $0.stato = .senzaRete; $0.erroreUsb = esito }
        while ancora() { Thread.sleep(forTimeInterval: 0.3) }
    }
    /// Video dell'Integra: flag del dump, poi il file più recente letto dal punto attuale, con SPS/PPS davanti.
    func leggiIntegra() {
        let a = imtapIndirizzo
        if a == SorgenteIntegra.indirizzoScollegata { scollegaIntegra(a); return }
        guard let adb = AdbIntegra() else {
            cambia { $0.stato = .senzaRete; $0.erroreUsb = "INTEGRA: adb not found on this Mac (Android platform-tools)." }
            while imtap && imtapIndirizzo == a && demo == nil { Thread.sleep(forTimeInterval: 0.3) }
            return
        }
        let e = adb.accendi()
        if !e.isEmpty {
            cambia { $0.stato = .senzaRete; $0.erroreUsb = e }
            Thread.sleep(forTimeInterval: 2); return
        }
        maiSaltare = true
        defer {
            // Cavo staccato (la sorgente è ancora questa): non si spegne niente. Riattaccando a drone acceso i goggles
            // non aprono un dump nuovo, quindi il video deve poter riprendere da quello in corso. (24 dic 2026)
            if !(imtap && imtapIndirizzo == a && demo == nil) { adb.imtapFerma(); adb.spegni() }
            AvvisoIntegra.azzera(); maiSaltare = false
        }
        Thread.detachNewThread { adb.pulisci() }    // in sottofondo: non tocca il dump in scrittura
        // USB veloce (21 dic 2026): se IM-TAP sui goggles espone l'interfaccia "HaloOS video" (ff/48/4f, bulk IN,
        // misurati 223 Mbit/s) il dump arriva da lì, senza il limite di adb (~25 Mbit/s). Altrimenti adb come prima.
        if usbVeloceIntegra(a, adb) { return }
        cambia { $0.stato = .attesa; $0.erroreUsb = ""; $0.codec = "H.264" }
        var controllato = adesso(), caduto = false, riacceso = adesso()
        while imtap && imtapIndirizzo == a && demo == nil {
            // la USB veloce può comparire dopo: si passa a lei appena c'è
            if leggiIntegraUsb(a, adb) { return }
            // la lettura adb è caduta (goggles riavviati o cavo staccato): appena rispondono si riprova da capo, una volta
            if caduto && adb.imtapInstallato() {
                caduto = false
                _ = adb.accendi()
                if usbVeloceIntegra(a, adb) { return }
                cambia { $0.stato = .attesa; $0.erroreUsb = ""; $0.codec = "H.264" }
            }
            let f = adb.ultimo()
            if f.isEmpty || !f.hasSuffix(".bin") {
                cambia { $0.stato = .attesa; $0.erroreUsb = "INTEGRA: waiting for the drone link (no video dump yet)." }
                // Auto-riaccensione (23 dic 2026): se i goggles si riavviano mentre aspettiamo, perdono il flag
                // del dump (sta in RAM) e senza questo il ciclo resterebbe bloccato finché non si cambia sorgente.
                // Ogni ~3 s lo ricreiamo, se i goggles rispondono su adb.
                if adesso() - riacceso >= 3 { riacceso = adesso(); if adb.imtapInstallato() { _ = adb.accendi() } }
                Thread.sleep(forTimeInterval: 1); continue
            }
            adb.chiudiLettori()    // uno solo alla volta
            AdbIntegra.registro("leggo \(f) (e i dump nuovi a ogni link)")
            let p = Process(), o = Pipe()
            p.executableURL = URL(fileURLWithPath: adb.adb); p.arguments = ["exec-out", SorgenteIntegra.script]
            p.standardOutput = o; p.standardError = FileHandle.nullDevice
            guard (try? p.run()) != nil else { Thread.sleep(forTimeInterval: 1); continue }
            let h = o.fileHandleForReading
            // niente fotogrammi chiave: l'immagine si ricostruisce a strisce in ~1,3 s, intanto non si mostra
            let testa = adb.intestazione(f)
            let par = testa?.parametri ?? SorgenteIntegra.parametri
            AdbIntegra.registro("flusso " + (testa == nil ? "H.264 (parametri di riserva)" : testa!.hevc ? "H.265" : "H.264"))
            ripartiDaSPS(); _ = prendiRicollega(); nascondiPer(SorgenteIntegra.ricostruzione)
            metti(par, adesso())
            var ultimoDato = adesso(), cercataUsb = adesso()
            // lettura in un altro thread: availableData blocca
            let lucchetto = NSLock(); var arrivati: [[UInt8]] = [], finito = false
            Thread.detachNewThread {
                while true {
                    let d = h.availableData
                    lucchetto.lock(); if d.isEmpty { finito = true } else { arrivati.append([UInt8](d)) }; lucchetto.unlock()
                    if d.isEmpty { break }
                }
            }
            while imtap && imtapIndirizzo == a && demo == nil {
                lucchetto.lock(); let pezzi = arrivati; arrivati.removeAll(); let fine = finito; lucchetto.unlock()
                let ora = adesso()
                if prendiRicollega() { ripartiDaSPS(); nascondiPer(SorgenteIntegra.ricostruzione); metti(par, ora) }
                for d in pezzi {
                    metti(d, ora); ultimoDato = ora
                    cambia { $0.stato = .video; $0.erroreUsb = ""; $0.byte += d.count; $0.ricevuti += 1 }
                }
                if fine { caduto = true; break }
                if ora - cercataUsb > 3 {
                    cercataUsb = ora
                    if let l = LettoreHalo.apri().0 { l.chiudi(); AdbIntegra.registro("USB veloce comparsa: lascio adb"); break }
                }
                if pezzi.isEmpty {
                    if ora - ultimoDato > 3 && statistiche.stato == .video { cambia { $0.stato = .attesa } }
                    // dump fermo: i goggles ne aprono uno nuovo solo a ogni link della O4
                    if ora - ultimoDato > 4 && statistiche.stato != .video && statistiche.erroreUsb.isEmpty {
                        cambia { $0.stato = .senzaRete; $0.erroreUsb = "INTEGRA: the goggles' video dump is not moving. Turn the drone off and on again: the goggles start a new dump at every link." }
                    }
                    Thread.sleep(forTimeInterval: 0.005)
                }
                if ora - controllato > 15 {
                    controllato = ora
                    let turno = AvvisoIntegra.turno
                    Thread.detachNewThread {
                        adb.pulisci()    // man mano: le cartelle chiuse (link ripartito) non servono più
                        let mb = adb.liberi(), mbit = adb.crescita()
                        var a = ""
                        if mbit > 28 { a = "O4 SENDING \(mbit) Mbit/s: USB carries ~30. Set the bitrate to 25 Mbps or the delay grows." }
                        if mb >= 0 && mb < 400 { a = "ONLY \(mb) MB LEFT ON THE GOGGLES: restart them soon." }
                        AvvisoIntegra.metti(a, turno)
                    }
                }
            }
            if p.isRunning { p.terminate() }
            AdbIntegra.registro("lettura finita")
            Thread.sleep(forTimeInterval: 0.3)
        }
    }
}

extension Ricevitore {
    /// USB veloce, avviando IM-TAP se è installato e non gira (i goggles ricollegano la USB, ~5 s).
    /// false = non disponibile (si usa adb).
    func usbVeloceIntegra(_ a: String, _ adb: AdbIntegra) -> Bool {
        if leggiIntegraUsb(a, adb) { return true }
        guard adb.imtapInstallato() && !adb.imtapAttivo() else { return false }
        cambia { $0.stato = .attesa; $0.erroreUsb = "INTEGRA: starting IM-TAP fast USB on the goggles…" }
        adb.imtapAvvia()    // la ferma leggiIntegra quando si cambia sorgente
        // La USB veloce compare quando i goggles ricollegano l'interfaccia. Si controlla ogni 0,25 s per passarci
        // appena c'è, con il conto alla rovescia a schermo; dopo 25 s si usa adb. (24 dic 2026)
        let inizio = adesso(), limite = 25.0
        while adesso() - inizio < limite && imtap && imtapIndirizzo == a && demo == nil {
            if leggiIntegraUsb(a, adb) { return true }
            let restano = Int(ceil(limite - (adesso() - inizio)))
            cambia { $0.stato = .attesa; $0.erroreUsb = "INTEGRA: starting IM-TAP fast USB on the goggles… (\(restano) s)" }
            Thread.sleep(forTimeInterval: 0.25)
        }
        adb.imtapFerma()
        AdbIntegra.registro("USB veloce IM-TAP non comparsa: uso adb")
        return false
    }
    /// Integra via USB veloce. false = interfaccia assente (si usa adb). true = usata finché c'era o finché la sorgente resta questa.
    func leggiIntegraUsb(_ a: String, _ adb: AdbIntegra) -> Bool {
        let (l, _) = LettoreHalo.apri()
        guard let lettore = l else { return false }
        AdbIntegra.registro("USB veloce: interfaccia \(lettore.numero) aperta")
        defer { lettore.chiudi(); AdbIntegra.registro("USB veloce: interfaccia chiusa") }
        cambia { $0.stato = .attesa; $0.erroreUsb = "INTEGRA: fast USB connected, waiting for the video."; $0.codec = "" }
        AvvisoIntegra.azzera()    // l'avviso sul limite di adb qui non vale
        ripartiDaSPS()
        var dati: [UInt8] = [], primo = true, halo = false
        var ultimoDato = adesso(), inizio = 0.0, controllato = adesso(), lettoO4 = 0.0, cercati = -10.0
        while imtap && imtapIndirizzo == a && demo == nil {
            let n = lettore.leggi(&dati)
            let ora = adesso()
            if n < 0 { cambia { $0.stato = .senzaRete; $0.erroreUsb = "INTEGRA: fast USB disconnected." }; break }
            if n == 0 {
                if ora - ultimoDato > 3 && statistiche.stato == .video { cambia { $0.stato = .attesa; $0.erroreUsb = "INTEGRA: fast USB connected, waiting for the video." } }
                continue
            }
            if primo {
                // con le intestazioni "H26S" di HaloOS o il dump così com'è (Annex-B): lo dicono i primi 4 byte
                primo = false; inizio = ora
                // IM-TAP manda testata + primo fotogramma chiave e poi salta al punto attuale:
                // l'immagine si ricostruisce a strisce in ~1,3 s, intanto non si mostra
                nascondiPer(SorgenteIntegra.ricostruzione)
                AdbIntegra.registro("USB veloce: " + (halo ? "pacchetti HaloOS" : "dump Annex-B"))
            }
            ultimoDato = ora
            let pezzi: [[UInt8]] = [dati]
            if !halo { dati.removeAll(keepingCapacity: true) }
            // Cavo riattaccato in volo: dump_ffs riprende da metà e non rimanda VPS/SPS/PPS, senza i quali non c'è immagine.
            // Stanno all'inizio del dump in corso (dump_ffs svuota solo dopo il primo MB): si leggono da lì.
            if statistiche.codec.isEmpty && ora - cercati > 2 && !pezzi.contains(where: { SorgenteIntegra.haParametri($0) }) {
                cercati = ora
                let f = adb.ultimo()
                if f.hasSuffix(".bin"), let t = adb.intestazione(f) {
                    AdbIntegra.registro("USB veloce: video ripreso a metà, parametri letti dal dump (\(t.hevc ? "H.265" : "H.264"))")
                    nascondiPer(SorgenteIntegra.ricostruzione); metti(t.parametri, ora)
                }
            }
            for d in pezzi {
                metti(d, ora)
                cambia { $0.stato = .video; $0.erroreUsb = ""; $0.byte += d.count; $0.ricevuti += 1 }
            }
            // il dump comincia a metà (niente VPS/SPS): finché la O4 non si ricollega non c'è immagine
            if statistiche.codec.isEmpty && ora - inizio > 3 {
                cambia { $0.erroreUsb = "INTEGRA: the video started mid-stream. Turn the O4 off and on: the picture starts clean at the next link." }
            }
            if ora - lettoO4 > 5 {
                lettoO4 = ora
                let turno = AvvisoIntegra.turno
                Thread.detachNewThread { AvvisoIntegra.leggiO4(adb, turno) }
            }
            if ora - controllato > 15 {
                controllato = ora
                let turno = AvvisoIntegra.turno
                Thread.detachNewThread { adb.pulisci(); let mb = adb.liberi(); AvvisoIntegra.metti(mb >= 0 && mb < 400 ? "ONLY \(mb) MB LEFT ON THE GOGGLES: restart them soon." : "", turno) }
            }
        }
        return true
    }
}

