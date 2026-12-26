// Condivisione ai telefoni (pubblica dalla 0.14): il video d'uscita, lo stesso di OBS e della
// diretta, va ai telefoni sulla stessa rete Wi-Fi del Mac. Il telefono inquadra il QR nel pannello e lo vede nel
// browser, senza app. Formato MJPEG (una JPEG dopo l'altra in una sola risposta HTTP): lo apre qualunque browser,
// anche da http:// senza certificato, e non accumula ritardo. Una codifica sola per tutti i telefoni; a chi resta
// indietro si saltano i fotogrammi invece di metterli in coda. Spenta di default, non si accende da sola.
import AppKit
import CoreImage
import CoreImage.CIFilterBuiltins
import Network

final class Condivisione {
    static let portaBase: UInt16 = 8080
    private let coda = DispatchQueue(label: "imlink.condivisione")
    private let codaJpeg = DispatchQueue(label: "imlink.condivisione.jpeg")
    private var ascolto: NWListener?
    private var porta: UInt16 = 0
    private final class Cliente { let c: NWConnection; var occupato = false; var ultimo = 0.0; init(_ c: NWConnection) { self.c = c } }
    private var clienti: [ObjectIdentifier: Cliente] = [:]   // solo dalla coda
    private var inCodifica = false, ultimo = 0.0            // solo dalla coda
    private var ultimaParte: Data?, ultimaT = 0.0           // ultimo fotogramma pronto (MJPEG) e il suo istante; solo dalla coda
    private lazy var ci = CIContext(mtlDevice: MTLCreateSystemDefaultDevice()!, options: [.cacheIntermediates: false])
    private let spazio = CGColorSpace(name: CGColorSpace.sRGB)!
    static let larghezza: CGFloat = 1280, fpsMax = 30.0, qualita = 0.7

    /// Chiamata quando cambia qualcosa da mostrare nel pannello (sempre sul main).
    var cambiato: () -> Void = {}
    private(set) var acceso = false
    private(set) var errore: String?

    func accendi() {
        guard !acceso else { return }
        acceso = true; errore = nil
        apri(Self.portaBase)
    }

    func spegni() {
        guard acceso else { return }
        acceso = false
        coda.async { [self] in
            ascolto?.cancel(); ascolto = nil; porta = 0
            for c in clienti.values { c.c.cancel() }
            clienti.removeAll()
            DispatchQueue.main.async { self.cambiato() }
        }
    }

    private func apri(_ p: UInt16) {
        coda.async { [self] in
            let par = NWParameters.tcp; par.allowLocalEndpointReuse = true
            (par.defaultProtocolStack.transportProtocol as? NWProtocolTCP.Options)?.noDelay = true   // niente Nagle: meno latenza
            guard let np = NWEndpoint.Port(rawValue: p), let l = try? NWListener(using: par, on: np) else { return prossima(p) }
            l.newConnectionHandler = { [weak self] c in self?.nuovo(c) }
            l.stateUpdateHandler = { [weak self] s in
                guard let self else { return }
                switch s {
                case .ready: porta = p; DispatchQueue.main.async { self.cambiato() }
                case .failed: l.cancel(); if ascolto === l { ascolto = nil; prossima(p) }
                default: break
                }
            }
            ascolto = l
            l.start(queue: coda)
        }
    }

    /// Porta occupata: prova le successive (fino a 8089).
    private func prossima(_ p: UInt16) {
        guard acceso else { return }
        if p < Self.portaBase + 9 { apri(p + 1) } else {
            DispatchQueue.main.async { self.errore = "no free port (8080–8089)"; self.cambiato() }
        }
    }

    // MARK: indirizzo e QR

    /// http://IP:porta del Mac sulla rete locale (Wi-Fi o cavo, anche l'hotspot del telefono), nil se non c'è rete.
    var indirizzo: String? {
        var p: UInt16 = 0; coda.sync { p = porta }
        guard acceso, p != 0, let ip = Self.ipLocale() else { return nil }
        return "http://\(ip)" + (p == 80 ? "" : ":\(p)")
    }

    var telefoni: Int { var n = 0; coda.sync { n = clienti.count }; return n }

    static func ipLocale() -> String? {
        var lista: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&lista) == 0, let primo = lista else { return nil }
        defer { freeifaddrs(lista) }
        var trovati: [(String, String)] = []
        for p in sequence(first: primo, next: { $0.pointee.ifa_next }) {
            let i = p.pointee
            guard let a = i.ifa_addr, a.pointee.sa_family == UInt8(AF_INET),
                  i.ifa_flags & UInt32(IFF_UP | IFF_RUNNING) == UInt32(IFF_UP | IFF_RUNNING), i.ifa_flags & UInt32(IFF_LOOPBACK) == 0 else { continue }
            let nome = String(cString: i.ifa_name)
            guard nome.hasPrefix("en") || nome.hasPrefix("bridge") else { continue }   // Wi-Fi, cavo, Condivisione Internet; niente VPN (utun)
            var h = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            guard getnameinfo(a, socklen_t(a.pointee.sa_len), &h, socklen_t(h.count), nil, 0, NI_NUMERICHOST) == 0 else { continue }
            let ip = String(cString: h)
            if ip.hasPrefix("169.254.") { continue }          // indirizzo automatico: nessuna rete vera
            trovati.append((nome, ip))
        }
        // Prima il Wi-Fi (en0 sui Mac portatili), poi il resto. La rete RNDIS dei G3 sul cavo (192.168.42.x) è un
        // "en" anche lei, ma lì non ci sono telefoni: va per ultima.
        trovati.sort { a, b in
            func peso(_ x: (String, String)) -> Int { x.1.hasPrefix("192.168.42.") ? 2 : (x.0 == "en0" ? 0 : 1) }
            return peso(a) < peso(b)
        }
        return trovati.first?.1
    }

    static func qr(_ testo: String, lato: CGFloat) -> NSImage? {
        let f = CIFilter.qrCodeGenerator()
        f.message = Data(testo.utf8); f.correctionLevel = "M"
        guard let img = f.outputImage else { return nil }
        let k = (lato / img.extent.width).rounded(.down)
        let grande = img.transformed(by: CGAffineTransform(scaleX: max(k, 1), y: max(k, 1)))
        let rep = NSCIImageRep(ciImage: grande)
        let n = NSImage(size: rep.size); n.addRepresentation(rep)
        return n
    }

    // MARK: video

    /// Dal flusso d'uscita (qualunque thread). Lavora solo se qualcuno guarda.
    func aggiungi(_ pb: CVPixelBuffer) {
        guard acceso else { return }
        coda.async { [self] in
            guard !clienti.isEmpty, !inCodifica else { return }
            let t = CACurrentMediaTime()
            guard t - ultimo >= 1 / Self.fpsMax - 0.004 else { return }
            ultimo = t; inCodifica = true
            codaJpeg.async { [self] in
                let w = CGFloat(CVPixelBufferGetWidth(pb))
                let k = min(1, Self.larghezza / max(w, 1))
                var img = CIImage(cvPixelBuffer: pb)
                if k < 1 { img = img.transformed(by: CGAffineTransform(scaleX: k, y: k)) }
                let jpg = ci.jpegRepresentation(of: img, colorSpace: spazio,
                                                options: [CIImageRepresentationOption(rawValue: kCGImageDestinationLossyCompressionQuality as String): Self.qualita])
                coda.async { [self] in
                    inCodifica = false
                    guard let j = jpg else { return }
                    // Un solo pacchetto MJPEG pronto (il più recente), uguale per tutti i telefoni.
                    var parte = Data("--imlink\r\nContent-Type: image/jpeg\r\nContent-Length: \(j.count)\r\n\r\n".utf8)
                    parte.append(j); parte.append(Data("\r\n".utf8))
                    ultimaParte = parte; ultimaT = t
                    pompa()
                }
            }
        }
    }

    /// Manda a ogni telefono pronto l'ultimo fotogramma disponibile: uno solo in volo per telefono, sempre il più
    /// recente, e si riparte quando l'invio precedente è finito. Chi resta indietro riceve meno fotogrammi (tutti
    /// freschi), mai una coda di fotogrammi vecchi che poi "rincorre".
    private func pompa() {
        guard let parte = ultimaParte else { return }
        for cl in clienti.values where !cl.occupato && cl.ultimo < ultimaT {
            cl.occupato = true; cl.ultimo = ultimaT
            cl.c.send(content: parte, completion: .contentProcessed { [weak self, weak cl] e in
                guard let self, let cl else { return }
                self.coda.async {
                    cl.occupato = false
                    if e != nil { self.togli(cl.c) } else { self.pompa() }
                }
            })
        }
    }

    // MARK: HTTP minimo

    private func nuovo(_ c: NWConnection) {
        c.stateUpdateHandler = { [weak self] s in
            switch s {
            case .failed, .cancelled: self?.togli(c)
            default: break
            }
        }
        c.start(queue: coda)
        c.receive(minimumIncompleteLength: 1, maximumLength: 8192) { [weak self] d, _, _, e in
            guard let self, e == nil, let d, let testo = String(data: d, encoding: .utf8) else { c.cancel(); return }
            let prima = testo.split(separator: "\r\n", maxSplits: 1).first ?? ""
            let parti = prima.split(separator: " ")
            guard parti.count >= 2, parti[0] == "GET" else { return self.rispondi(c, "405 Method Not Allowed", "text/plain", Data("GET only".utf8)) }
            let via = parti[1].split(separator: "?").first.map(String.init) ?? "/"
            switch via {
            case "/", "/index.html":
                self.rispondi(c, "200 OK", "text/html; charset=utf-8", Data(Self.pagina.utf8))
            case "/video":
                let h = "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=imlink\r\n" +
                        "Cache-Control: no-cache, no-store, must-revalidate\r\nPragma: no-cache\r\nConnection: close\r\n\r\n"
                c.send(content: Data(h.utf8), completion: .contentProcessed { [weak self] e in
                    guard let self, e == nil else { c.cancel(); return }
                    self.clienti[ObjectIdentifier(c)] = Cliente(c)
                    self.pompa()                                  // subito l'ultimo fotogramma, senza aspettare il prossimo
                    DispatchQueue.main.async { self.cambiato() }
                })
            case "/favicon.ico":
                self.rispondi(c, "404 Not Found", "text/plain", Data())
            default:
                self.rispondi(c, "404 Not Found", "text/plain", Data("Not found".utf8))
            }
        }
    }

    private func rispondi(_ c: NWConnection, _ stato: String, _ tipo: String, _ corpo: Data) {
        var r = Data("HTTP/1.1 \(stato)\r\nContent-Type: \(tipo)\r\nContent-Length: \(corpo.count)\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n".utf8)
        r.append(corpo)
        c.send(content: r, completion: .contentProcessed { _ in c.cancel() })
    }

    private func togli(_ c: NWConnection) {
        coda.async { [self] in
            if clienti.removeValue(forKey: ObjectIdentifier(c)) != nil { DispatchQueue.main.async { self.cambiato() } }
            c.cancel()
        }
    }

    /// Pagina per il telefono: video a tutto schermo, si ricollega da sola se il Mac sparisce un momento.
    static let pagina = """
    <!DOCTYPE html>
    <html lang="en"><head><meta charset="utf-8">
    <meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
    <meta name="apple-mobile-web-app-capable" content="yes"><meta name="theme-color" content="#000000">
    <title>IM-LINK live</title>
    <style>
    html,body{margin:0;height:100%;background:#000;color:#fed401;font:600 14px -apple-system,system-ui,sans-serif;overflow:hidden}
    #v{position:fixed;inset:0;width:100%;height:100%;object-fit:contain;background:#000}
    #s{position:fixed;left:0;right:0;top:45%;text-align:center;opacity:.9}
    #b{position:fixed;left:12px;top:calc(env(safe-area-inset-top) + 10px);font-size:12px;letter-spacing:.08em;opacity:.75;pointer-events:none}
    </style></head><body>
    <img id="v" alt=""><div id="s">Connecting to IM-LINK…</div><div id="b">IM-LINK · LIVE</div>
    <script>
    var v=document.getElementById('v'),s=document.getElementById('s'),t;
    function go(){s.style.display='block';s.textContent='Connecting to IM-LINK…';v.src='/video?'+Date.now();}
    v.onload=function(){s.style.display='none';};
    v.onerror=function(){s.style.display='block';s.textContent='IM-LINK is not sharing. Retrying…';clearTimeout(t);t=setTimeout(go,2000);};
    document.addEventListener('visibilitychange',function(){if(!document.hidden)go();});
    v.onclick=function(){var e=document.documentElement;(e.requestFullscreen||e.webkitRequestFullscreen||function(){}).call(e);};
    go();
    </script></body></html>
    """
}
