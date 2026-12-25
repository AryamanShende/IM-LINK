import Foundation
import IOKit

// Sorgente "Auto (USB)" (24 dic 2026, regole di Ivan): guarda che goggles ci sono sul cavo e sceglie da sola.
//   Integra → INTEGRA · IM-TAP;  N3 → IM-TAP (non hanno la liveview DJI);
//   G3 con IM-TAP in ascolto → IM-TAP;  G3 di serie (niente adb) → liveview DJI sul cavo (OTG).
// Mai il Wi-Fi: quello si sceglie a mano. Senza goggles sul cavo si resta sull'ultima scelta e si aspetta.
// Sola lettura: sui goggles legge /proc/net/tcp e basta.
final class SorgenteAuto {
    enum Scelta { case integra, imtap, liveview }
    struct Cavo: Equatable {
        var integra = false, g3 = false, n3 = false
        /// Nome da mostrare sotto il disegno nella schermata d'attesa (idea di Ivan, 24 dic 2026). nil = niente sul cavo.
        var modello: String? {
            if integra && g3 { return "2 goggles connected" }
            return integra ? "Goggles Integra" : n3 ? "Goggles N3" : g3 ? "Goggles 3" : nil
        }
    }
    /// cavo(), rifatto al massimo ogni secondo: lo legge la schermata d'attesa. Solo dal thread principale.
    private static var ultimoCavo: (quando: Double, cavo: Cavo) = (-10, Cavo())
    static func cavoRecente() -> Cavo {
        let ora = ProcessInfo.processInfo.systemUptime
        if ora - ultimoCavo.quando > 0.9 { ultimoCavo = (ora, cavo()) }
        return ultimoCavo.cavo
    }

    /// La regola, senza effetti. `prima` resta quando sul cavo non c'è niente: l'Integra sparisce per qualche
    /// secondo mentre avvia la USB veloce, e cambiare sorgente lì fermerebbe l'avvio.
    static func decidi(_ c: Cavo, tap: Bool, prima: Scelta?) -> Scelta? {
        if c.integra && c.g3 { return prima ?? .integra }    // due goggles: la schermata INTEGRA dice di staccarne uno
        if c.integra { return .integra }
        if c.n3 { return .imtap }
        if c.g3 { return tap ? .imtap : .liveview }
        return prima
    }

    /// Un G3 con HaloOS può presentarsi come 2ca3:0021, l'ID dell'Integra: lo dice il nome. Senza questo controllo
    /// Auto gli accenderebbe il dump, che va acceso solo sugli Integra.
    static func classifica(_ prodotto: Int, _ nome: String, _ c: inout Cavo) {
        let n = nome.uppercased()
        if n.contains("GOGGLES_N3") { c.g3 = true; c.n3 = true }
        else if prodotto == 0x20 || (prodotto == 0x21 && n.contains("GOGGLES3")) { c.g3 = true }
        else if prodotto == 0x21 { c.integra = true }
    }
    static func cavo() -> Cavo {
        var it: io_iterator_t = 0, c = Cavo()
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it) == KERN_SUCCESS else { return c }
        defer { IOObjectRelease(it) }
        func v(_ s: io_service_t, _ k: String) -> Any? { IORegistryEntryCreateCFProperty(s, k as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() }
        while case let s = IOIteratorNext(it), s != 0 {
            if (v(s, "idVendor") as? NSNumber)?.intValue == 0x2CA3 {
                let nome = (v(s, "USB Product Name") ?? v(s, "kUSBProductString")) as? String ?? ""
                classifica((v(s, "idProduct") as? NSNumber)?.intValue ?? -1, nome, &c)
            }
            IOObjectRelease(s)
        }
        return c
    }

    /// IM-TAP in ascolto sulla 5901 (0x170D, stato 0A)? adb da solo non basta: c'è anche con altre mod o con IM-TAP spento.
    static func inAscolto(_ proc: String) -> Bool {
        proc.range(of: #":170D\s+[0-9A-F]+:0000\s+0A\b"#, options: [.regularExpression, .caseInsensitive]) != nil
    }
    fileprivate static func tapInAscolto() -> Bool {
        guard let adb = AdbIntegra() else { return false }
        return inAscolto(adb.sh("cat /proc/net/tcp /proc/net/tcp6 2>/dev/null | grep -i ':170D '", 4))
    }

    /// Su questo Mac c'è il guardiano di IM-TAP: un G3 appena acceso sta quasi certo per caricarla.
    private static let guardiano = FileManager.default.fileExists(atPath: NSHomeDirectory() + "/Library/LaunchAgents/com.imtap.boot.plist")
    /// G3 sul cavo da poco e IM-TAP non ancora in ascolto: caricandosi riavvia il video dei goggles (37 s misurati il
    /// 24 dic 2026 con la 0.1.39), quindi non è il momento di accendere la O4. Dopo 60 s lo si considera di serie.
    var tapInArrivo: Bool { con { _attivo && Self.guardiano && _g3Da.map { ProcessInfo.processInfo.systemUptime - $0 < 60 } ?? false } }

    // MARK: controllo dal vivo, in un thread suo (adb può metterci secondi)
    private let lucchetto = NSLock()
    private var _attivo = false, _scelta: Scelta?, _tapVideo = false, partito = false, _g3Da: Double?
    private func con<T>(_ f: () -> T) -> T { lucchetto.lock(); defer { lucchetto.unlock() }; return f() }

    var scelta: Scelta? { con { _scelta } }
    /// Il video IM-TAP sta arrivando: inutile interrogare i goggles.
    var tapVideo: Bool { get { con { _tapVideo } } set { con { _tapVideo = newValue } } }
    var attivo: Bool {
        get { con { _attivo } }
        set {
            let avvia: Bool = con {
                if newValue && !_attivo { _scelta = nil; _g3Da = nil }
                _attivo = newValue
                if newValue && !partito { partito = true; return true }
                return false
            }
            if avvia { Thread.detachNewThread { [unowned self] in self.giro() } }
        }
    }
    private func giro() {
        var tap = false, mancate = 0, ultimo = -10.0, prima = Cavo(), vistoG3 = -10.0
        while true {
            guard attivo else { tap = false; mancate = 0; ultimo = -10; prima = Cavo(); Thread.sleep(forTimeInterval: 0.3); continue }
            let c = Self.cavo(), ora = ProcessInfo.processInfo.systemUptime
            if c != prima { prima = c; ultimo = -10; if c.g3 { tap = false; mancate = 0 } }
            if c.g3 && !c.n3 && !c.integra && !tapVideo && ora - ultimo > 3 {
                ultimo = ora
                // per lasciare IM-TAP servono 3 giri a vuoto: un suo riavvio non deve far saltare la sorgente
                if Self.tapInAscolto() { tap = true; mancate = 0 } else { mancate += 1; if mancate >= 3 { tap = false } }
            }
            con {
                guard _attivo else { return }
                _scelta = Self.decidi(c, tap: tap, prima: _scelta)
                if c.g3 && !c.n3 && !c.integra && !tap { if _g3Da == nil { _g3Da = ora }; vistoG3 = ora }
                else if c != Cavo() || ora - vistoG3 > 6 { _g3Da = nil }       // sparito per un attimo: l'attesa continua
            }
            Thread.sleep(forTimeInterval: 1)
        }
    }
}

/// Controlli mostrati nella tab Source (come su Windows): adb trovato, goggles sul cavo, IM-TAP in ascolto.
/// Girano in un thread suo perché adb può metterci secondi; il pannello li legge sul thread principale.
final class Diagnostica {
    struct Stato: Equatable { var adb = false, goggles = false, imtap = false }
    private let lucchetto = NSLock()
    private var _stato = Stato()
    private var _video = false            // video IM-TAP/Integra in arrivo: allora IM-TAP c'è di sicuro, niente adb
    private var partito = false
    var stato: Stato { lucchetto.lock(); defer { lucchetto.unlock() }; return _stato }
    var videoImtap: Bool { get { lucchetto.lock(); defer { lucchetto.unlock() }; return _video } set { lucchetto.lock(); _video = newValue; lucchetto.unlock() } }
    var cambiato: () -> Void = {}         // sul main
    func accendi() {
        lucchetto.lock(); let gia = partito; partito = true; lucchetto.unlock()
        guard !gia else { return }
        Thread.detachNewThread { [unowned self] in self.giro() }
    }
    private func giro() {
        while true {
            let adb = AdbIntegra() != nil
            let c = SorgenteAuto.cavo()
            let goggles = c.g3 || c.n3 || c.integra
            let imtap = videoImtap ? true : (goggles && adb ? SorgenteAuto.tapInAscolto() : false)
            let nuovo = Stato(adb: adb, goggles: goggles, imtap: imtap)
            lucchetto.lock(); let cambia = nuovo != _stato; _stato = nuovo; lucchetto.unlock()
            if cambia { DispatchQueue.main.async { [weak self] in self?.cambiato() } }
            Thread.sleep(forTimeInterval: 2.5)
        }
    }
}
