// Replay al rallentatore (tasto M): gli ultimi 10 s dell'uscita, presi dalla memoria del replay,
// decodificati un fotogramma alla volta e mostrati più lenti. Si vedono solo i fotogrammi che
// arrivano davvero: a 100 fps rallentato 4× sono 25 fps fluidi (o 2× = 50), a 50/60 fps rallentato 2× sono 25/30.
import CoreMedia
import VideoToolbox

final class Rallenty {
    /// Quanti secondi va in slow-mo: si sceglie tirando il bordo sinistro del riquadro giallo nella regia (2–30 s).
    static var secondi: Double {
        get { let v = UserDefaults.standard.double(forKey: "slowmoSecondi"); return v >= 2 ? min(v, 30) : 10 }
        set { UserDefaults.standard.set(min(max(newValue.rounded(), 2), 30), forKey: "slowmoSecondi") }
    }
    private let lucchetto = NSLock()
    private var _attivo = false, _ferma = false
    var attivo: Bool { lucchetto.lock(); defer { lucchetto.unlock() }; return _attivo }
    func ferma() { lucchetto.lock(); _ferma = true; lucchetto.unlock() }
    private var fermato: Bool { lucchetto.lock(); defer { lucchetto.unlock() }; return _ferma }

    /// Quante volte più lento (Ivan, 18 dic 2026): a 50/60 fps sempre 2×; a 100 fps 2× o 4×, a scelta sulla striscia della regia.
    static func fattore(_ fps: Double) -> Double { fps >= 90 && quattro ? 4 : 2 }
    /// I fattori possibili con questa sorgente.
    static func fattori(_ fps: Double) -> [Double] { fps >= 90 ? [2, 4] : [2] }
    /// A 100 fps: 4× (vero) o 2×. Salvato.
    static var quattro: Bool {
        get { UserDefaults.standard.object(forKey: "slowmo4x") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "slowmo4x") }
    }

    /// `mostra` riceve ogni immagine (BGRA) dal thread del rallentatore; `fine` arriva sul thread principale.
    func avvia(_ pezzi: [CMSampleBuffer], fattore: Double, mostra: @escaping (CVPixelBuffer) -> Void, fine: @escaping (Int) -> Void) {
        guard let primo = pezzi.first, let fmt = CMSampleBufferGetFormatDescription(primo) else { return fine(0) }
        lucchetto.lock(); _attivo = true; _ferma = false; lucchetto.unlock()
        Thread.detachNewThread { [self] in
            var mostrate = 0
            defer {
                lucchetto.lock(); _attivo = false; lucchetto.unlock()
                DispatchQueue.main.async { fine(mostrate) }
            }
            let attr: [String: Any] = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
                                       kCVPixelBufferIOSurfacePropertiesKey as String: [:],
                                       kCVPixelBufferMetalCompatibilityKey as String: true]
            var s: VTDecompressionSession?
            guard VTDecompressionSessionCreate(allocator: nil, formatDescription: fmt, decoderSpecification: nil,
                                               imageBufferAttributes: attr as CFDictionary, outputCallback: nil,
                                               decompressionSessionOut: &s) == noErr, let s = s else { return }
            defer { VTDecompressionSessionInvalidate(s) }
            let t0 = CMSampleBufferGetPresentationTimeStamp(primo).seconds
            let inizio = adesso()
            for sb in pezzi {
                if fermato { break }
                var img: CVPixelBuffer?
                // senza riordino dei fotogrammi (vedi Replay): la decodifica è sincrona e in ordine
                VTDecompressionSessionDecodeFrame(s, sampleBuffer: sb, flags: [], infoFlagsOut: nil) { st, _, pb, _, _ in
                    if st == noErr { img = pb }
                }
                guard let pb = img else { continue }
                let quando = inizio + (CMSampleBufferGetPresentationTimeStamp(sb).seconds - t0) * fattore
                let attesa = quando - adesso()
                if attesa > 0 { Thread.sleep(forTimeInterval: attesa) }
                if fermato { break }
                mostra(pb); mostrate += 1
            }
        }
    }
}
