// Lettura dell'interfaccia USB veloce dei goggles (classe ff/48/4f, "HaloOS video", un endpoint bulk IN).
// La usa la sorgente INTEGRA: IM-TAP sui goggles (con HaloOS) manda qui il dump del video del drone.
// Solo lettura: IM-LINK non manda niente su questa interfaccia.
import Foundation
import IOUSBHost

/// Interfaccia "HaloOS video" aperta e il suo endpoint bulk IN.
final class LettoreHalo {
    private let ifc: IOUSBHostInterface
    private let pipe: IOUSBHostPipe
    private let buf = NSMutableData(length: 1 << 20)!
    let numero: Int

    private static func proprieta(_ s: io_service_t, _ k: String) -> Int {
        (IORegistryEntryCreateCFProperty(s, k as CFString, kCFAllocatorDefault, 0)?.takeRetainedValue() as? NSNumber)?.intValue ?? -1
    }

    /// Cerca l'interfaccia per classe (non per numero) e la apre. nil + motivo se non c'è.
    static func apri() -> (LettoreHalo?, String) {
        var it: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostInterface"), &it) == KERN_SUCCESS else { return (nil, "USB not available") }
        defer { IOObjectRelease(it) }
        var trovata: io_service_t = 0
        while case let s = IOIteratorNext(it), s != 0 {
            if trovata == 0 && proprieta(s, "idVendor") == 0x2CA3 && proprieta(s, "bInterfaceClass") == 0xFF
                && proprieta(s, "bInterfaceSubClass") == 0x48 && proprieta(s, "bInterfaceProtocol") == 0x4F { trovata = s; continue }
            IOObjectRelease(s)
        }
        guard trovata != 0 else { return (nil, "USB: no fast video interface on the USB-C cable.") }
        defer { IOObjectRelease(trovata) }
        do {
            let ifc = try IOUSBHostInterface(__ioService: trovata, options: [], queue: DispatchQueue(label: "halo-usb"), interestHandler: nil)
            let cd = ifc.configurationDescriptor, id = ifc.interfaceDescriptor
            var ep: UnsafePointer<IOUSBEndpointDescriptor>? = nil, epIn = 0
            while let e = IOUSBGetNextEndpointDescriptor(cd, id, ep.map { UnsafeRawPointer($0).assumingMemoryBound(to: IOUSBDescriptorHeader.self) }) {
                if e.pointee.bmAttributes & 3 == 2 && e.pointee.bEndpointAddress & 0x80 != 0 { epIn = Int(e.pointee.bEndpointAddress) }
                ep = e
            }
            guard epIn != 0 else { ifc.destroy(); return (nil, "USB: video interface without a bulk IN endpoint") }
            let pipe = try ifc.copyPipe(withAddress: epIn)
            return (LettoreHalo(ifc, pipe, Int(id.pointee.bInterfaceNumber)), "")
        } catch {
            return (nil, "USB: can't open the video interface (\(error.localizedDescription))")
        }
    }

    private init(_ i: IOUSBHostInterface, _ p: IOUSBHostPipe, _ n: Int) { ifc = i; pipe = p; numero = n }

    /// Un trasferimento USB (attesa massima 1 s). -1 = goggles staccati o interfaccia chiusa.
    func leggi(_ into: inout [UInt8]) -> Int {
        var got = 0
        do { try pipe.__sendIORequest(with: buf, bytesTransferred: &got, completionTimeout: 1.0) }
        catch {
            let c = (error as NSError).code
            if got == 0 && Int32(truncatingIfNeeded: c) != kIOReturnTimeout { return -1 }
        }
        if got > 0 { into.append(contentsOf: UnsafeRawBufferPointer(start: buf.bytes, count: got)) }
        return got
    }

    func chiudi() { ifc.destroy() }
}

