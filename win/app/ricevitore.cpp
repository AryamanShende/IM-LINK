// Stessa logica e stessi byte di mac/app/Ricevitore.swift e bin/glz-wifi-rx, copiati dalla cattura
// DJI Fly del 7 dic 2026: cambiano solo sessione e contatori. Nessun comando ai goggles: solo avvio
// e conferme.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <cstdlib>
#include <mstcpip.h>
#include <windows.h>
#include <setupapi.h>
#include <devpropdef.h>
#include <atomic>
#include <algorithm>
#include <array>
#include <map>
#include <random>
#include <cstdio>
#include <thread>
#include "ricevitore.h"
#include "tempo.h"

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace {

constexpr std::array<uint8_t, 48> kAvvio = {
    0x30, 0x80, 0xf3, 0x7f, 0x00, 0x00, 0x00, 0x3c, 0x98, 0xff, 0x64, 0x00, 0x64, 0x00, 0xc0, 0x05,
    0x14, 0x00, 0x00, 0x64, 0x00, 0x00, 0x01, 0x90, 0x01, 0xc0, 0x05, 0x14, 0x00, 0x00, 0x64, 0x00,
    0x14, 0x00, 0x64, 0x00, 0xc0, 0x05, 0x14, 0x00, 0x00, 0x64, 0x00, 0x01, 0x01, 0x04, 0x01, 0x02 };
constexpr std::array<uint8_t, 34> kConferma = {
    0x22, 0x80, 0xf3, 0x7f, 0x00, 0x00, 0x04, 0x2a, 0x18, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x98, 0xff, 0x98, 0xff, 0x00, 0x00, 0x00, 0x00, 0x98, 0xff, 0x98, 0xff, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00 };
constexpr uint16_t kSeme = 0xff98;
constexpr double kAttesaBuco = 0.080;        // attesa di un pacchetto mancante prima di saltarlo
constexpr double kMaxAttesa = 0.4;           // liveview DJI: decodifica più indietro di così, si riparte dal prossimo SPS
constexpr size_t kMaxArretrato = 6000000;    // byte, solo per non riempire la memoria

uint16_t u16(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }

uint8_t xor7(const uint8_t *p) {
    uint8_t x = 0;
    for (int i = 0; i < 7; i++) x ^= p[i];
    return x;
}

template <size_t N> std::array<uint8_t, N> completa(std::array<uint8_t, N> p, uint16_t sessione) {
    p[2] = uint8_t(sessione); p[3] = uint8_t(sessione >> 8);
    p[7] = xor7(p.data());
    return p;
}

/// "a" viene dopo "b" (o è uguale), con i contatori a 16 bit che ripartono da zero.
bool dopo(uint16_t a, uint16_t b) { return uint16_t(a - b) < 0x8000; }

std::optional<size_t> trovaSPS(const std::vector<uint8_t> &d) {
    for (size_t i = 0; i + 5 <= d.size(); i++)
        if (!d[i] && !d[i + 1] && !d[i + 2] && d[i + 3] == 1 && (d[i + 4] & 0x1f) == 7) return i;
    return std::nullopt;
}


}  // namespace

void Ricevitore::parti() {
    // Due thread: se la decodifica rallenta, le conferme ai goggles continuano.
    std::thread([this] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        ricevi();
    }).detach();
    std::thread([this] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        svuota();
    }).detach();
}


// --- coda verso la decodifica

void Ricevitore::svuota() {
    for (;;) {
        Pezzo p;
        {
            std::unique_lock<std::mutex> l(mcoda_);
            coda_.wait(l, [this] { return !pezzi_.empty(); });
            p = std::move(pezzi_.front());
            pezzi_.pop_front();
            inLavoro_ = p.arrivo;
        }
        if (consuma) consuma(p.dati, p.salto, p.arrivo);
        std::lock_guard<std::mutex> l(mcoda_);
        arretrato_ -= p.dati.size();
        inLavoro_.reset();
    }
}

void Ricevitore::metti(Dati d, double t) {
    std::lock_guard<std::mutex> l(mcoda_);
    const double vecchio = inLavoro_ ? t - *inLavoro_ : pezzi_.empty() ? 0 : t - pezzi_.front().arrivo;
    const double maxAttesa = kMaxAttesa;
    const size_t maxArretrato = kMaxArretrato;
    if ((vecchio > maxAttesa || arretrato_ > maxArretrato) && !cercaSPS_) {
        for (const Pezzo &p : pezzi_) arretrato_ -= p.dati.size();
        pezzi_.clear();
        cercaSPS_ = true;                    // si riparte dal prossimo SPS
        std::lock_guard<std::mutex> s(lucchetto_);
        st_.salti++;
    }
    if (cercaSPS_) {                        // si parte (o riparte) solo da un SPS
        std::optional<size_t> i;
        {
            i = trovaSPS(d);
            if (!i) return;
        }
        d.erase(d.begin(), d.begin() + ptrdiff_t(*i));
        cercaSPS_ = false;
        salto_ = true;
    }
    arretrato_ += d.size();
    pezzi_.push_back({ std::move(d), salto_, t });
    salto_ = false;
    coda_.notify_one();
}

// --- rete

namespace {

// Cavo USB-C: i goggles sono una scheda di rete RNDIS (USB 2CA3:0020) che Windows riconosce da solo.
// Non danno l'indirizzo al PC: il PC deve avere 192.168.60.1, i goggles sono 192.168.60.2:9003
// (vedi mac/app/usb.m e NOTICE). Provato a mano sul PC l'11 dic 2026.
constexpr char kCavoGoggles[] = "192.168.60.2";
constexpr uint16_t kCavoPorta = 9003;
constexpr uint32_t kCavoRete = 0xc0a83c00;      // 192.168.60.0/24

struct Scheda { unsigned long indice; std::string nome; std::vector<uint32_t> ip; };   // ip in ordine dell'host

std::vector<Scheda> schede() {
    std::vector<Scheda> v;
    ULONG n = 32 << 10, r = ERROR_BUFFER_OVERFLOW;
    std::vector<uint8_t> b;
    const ULONG opz = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    for (int i = 0; i < 3 && r == ERROR_BUFFER_OVERFLOW; i++) {
        b.resize(n);
        r = GetAdaptersAddresses(AF_INET, opz, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data()), &n);
    }
    if (r != NO_ERROR) return v;
    for (auto *a = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        Scheda s{ a->IfIndex, a->AdapterName, {} };
        for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
            const auto *x = reinterpret_cast<const sockaddr_in *>(u->Address.lpSockaddr);
            if (x->sin_family == AF_INET) s.ip.push_back(ntohl(x->sin_addr.s_addr));
        }
        v.push_back(std::move(s));
    }
    return v;
}

/// Goggles DJI sul cavo, per il nome sotto il disegno e il semaforo (come SorgenteAuto del Mac).
/// Su Windows il nome dato dai goggles è la "descrizione riportata dal bus"; si guardano anche nome e descrizione del
/// dispositivo. 2ca3:0021 è G3 se il nome dice GOGGLES3, altrimenti altri goggles. Le interfacce (&MI_) non contano.
int cercaGoggles() {
    static const DEVPROPKEY kBus = { { 0x540b947e, 0x8b40, 0x45bc, { 0xa8, 0xa2, 0x6a, 0x0b, 0x89, 0x4c, 0xbd, 0xa2 } }, 4 };
    const HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return 0;
    int r = 0;
    SP_DEVINFO_DATA d = { sizeof d };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
        wchar_t id[512] = {};
        if (!SetupDiGetDeviceInstanceIdW(set, &d, id, 511, nullptr)) continue;
        _wcsupr_s(id);
        const bool p20 = wcsstr(id, L"VID_2CA3&PID_0020") != nullptr, p21 = wcsstr(id, L"VID_2CA3&PID_0021") != nullptr;
        if ((!p20 && !p21) || wcsstr(id, L"&MI_")) continue;
        std::wstring nomi;
        wchar_t t[512] = {};
        DEVPROPTYPE tipo = 0;
        if (SetupDiGetDevicePropertyW(set, &d, &kBus, &tipo, reinterpret_cast<BYTE *>(t), sizeof t - 2, nullptr, 0) && tipo == DEVPROP_TYPE_STRING) nomi += t;
        for (DWORD p : { DWORD(SPDRP_FRIENDLYNAME), DWORD(SPDRP_DEVICEDESC) }) {
            wchar_t u[512] = {};
            if (SetupDiGetDeviceRegistryPropertyW(set, &d, p, nullptr, reinterpret_cast<BYTE *>(u), sizeof u - 2, nullptr)) { nomi += L"|"; nomi += u; }
        }
        for (wchar_t &c : nomi) c = wchar_t(towupper(c));
        if (p20 || nomi.find(L"GOGGLES3") != std::wstring::npos) r |= kG3;
        else r |= kAltri;
    }
    SetupDiDestroyDeviceInfoList(set);
    return r;
}

/// La scheda di rete è dei goggles? Lo dice l'identificativo USB del dispositivo (2CA3 = DJI).
/// Così non si tocca mai la scheda di un telefono Android collegato per condividere internet.
bool deiGoggles(const std::string &nome) {
    const std::string k = "SYSTEM\\CurrentControlSet\\Control\\Network\\{4D36E972-E325-11CE-BFC1-08002BE10318}\\" + nome + "\\Connection";
    char v[512];
    DWORD n = sizeof v;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, k.c_str(), "PnPInstanceId", RRF_RT_REG_SZ, nullptr, v, &n) != ERROR_SUCCESS) return false;
    std::string id(v);
    for (char &c : id) c = char(toupper(static_cast<unsigned char>(c)));
    return id.find("VID_2CA3") != std::string::npos;
}

std::atomic<int> g_goggles{ 0 };
std::atomic<bool> g_cercaInCorso{ false };
std::atomic<double> g_cercaVisto{ -10 };

}  // namespace

int gogglesSulCavo(bool cerca) {
    if (cerca && adesso() - g_cercaVisto > 1 && !g_cercaInCorso.exchange(true)) {
        g_cercaVisto = adesso();
        std::thread([] { g_goggles = cercaGoggles(); g_cercaInCorso = false; }).detach();
    }
    return g_goggles;
}


void Ricevitore::ricevi() {
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return;
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    for (int mb : { 8, 4, 2, 1 }) {
        const int n = mb << 20;
        if (setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char *>(&n), sizeof n) == 0) break;
    }
    // Windows darebbe errore in ricezione se i goggles non sono ancora in ascolto: non ci interessa.
    BOOL no = FALSE;
    DWORD nb = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &no, sizeof no, nullptr, 0, &nb, nullptr, nullptr);

    in_addr wifi = {};
    inet_pton(AF_INET, ip_.c_str(), &wifi);
    const uint32_t reteWifi = ntohl(wifi.s_addr) & 0xffffff00;
    sockaddr_in dest = {};
    dest.sin_family = AF_INET;
    bool usb = false;
    auto punta = [&](bool cavo) {
        usb = cavo;
        dest.sin_port = htons(cavo ? kCavoPorta : porta_);
        inet_pton(AF_INET, cavo ? kCavoGoggles : ip_.c_str(), &dest.sin_addr);
    };
    punta(false);
    auto manda = [&](const auto &p) {       // se la rete è giù l'errore si ignora: si riprova
        sendto(s, reinterpret_cast<const char *>(p.data()), int(p.size()), 0,
               reinterpret_cast<const sockaddr *>(&dest), sizeof dest);
    };
    auto cambia = [&](auto f) { std::lock_guard<std::mutex> l(lucchetto_); f(st_); };

    std::mt19937 caso{ std::random_device{}() };
    uint16_t sessione = 0;
    bool risposto = false, rete = false;
    std::optional<uint16_t> atteso;
    std::map<uint16_t, std::pair<double, Dati>> inAnticipo;
    uint16_t inizio = kSeme, fine = kSeme;
    double ultimoAvvio = 0, ultimoVideo = 0, ultimaConferma = 0, ultimoControllo = -10, sessioneDa = 0;

    auto nuovaSessione = [&](double ora) {
        sessione = uint16_t(std::uniform_int_distribution<int>(0x1000, 0xfff0)(caso) & 0xfff8);
        risposto = false; atteso.reset(); inAnticipo.clear();
        inizio = fine = kSeme;
        { std::lock_guard<std::mutex> l(mcoda_); cercaSPS_ = true; }
        manda(completa(kAvvio, sessione));
        ultimoAvvio = ultimoVideo = sessioneDa = ora;
    };

    std::vector<uint8_t> b(65536);
    for (;;) {
        double ora = adesso();
        if (ora - ultimoControllo > 1) {
            ultimoControllo = ora;
            // Il cavo ha la precedenza sul Wi-Fi. Per il Wi-Fi basta un indirizzo nella rete dei goggles.
            bool wifiOk = fisso_ && ip_.rfind("127.", 0) == 0;
            Cavo cavo = Cavo::nessuno;
            unsigned long indice = 0;
            for (const Scheda &x : schede()) {
                bool sua = false;
                for (uint32_t a : x.ip) {
                    if ((a & 0xffffff00) == reteWifi) wifiOk = true;
                    if ((a & 0xffffff00) == kCavoRete) sua = true;
                }
                if (fisso_ || cavo == Cavo::pronto || !deiGoggles(x.nome)) continue;
                cavo = sua ? Cavo::pronto : Cavo::senzaIndirizzo;
                indice = x.indice;
            }
            if (soloCavo) wifiOk = false;                           // Auto: il Wi-Fi si sceglie solo a mano
            const bool viaCavo = cavo == Cavo::pronto;
            if (viaCavo != usb) { punta(viaCavo); rete = false; }   // cambio di strada: sessione nuova
            const bool c = viaCavo || wifiOk;
            if (c && !rete) nuovaSessione(ora);
            rete = c;
            cambia([&](Statistiche &x) { x.usb = viaCavo; x.cavo = cavo; x.cavoIndice = indice; });
            if (!c) cambia([](Statistiche &x) { x.stato = Stato::senzaRete; x.pronto = false; });
        }
        if (!rete) { Sleep(200); continue; }

        // Video fermo da 2 s, oppure nessun video da 10 s nonostante gli avvii: sessione nuova.
        if (atteso && ora - ultimoVideo > 2) {
            nuovaSessione(ora);
            cambia([](Statistiche &x) { x.stato = Stato::attesa; });
        } else if (!atteso && ora - sessioneDa > 10) {
            const Stato n = risposto ? Stato::muto : Stato::attesa;
            nuovaSessione(ora);
            cambia([n](Statistiche &x) { x.stato = n; });
        } else if (!atteso) {
            cambia([](Statistiche &x) { if (x.stato == Stato::senzaRete) x.stato = Stato::attesa; });
        }

        // Si aspetta al massimo 5 ms (SO_RCVTIMEO di Windows non è abbastanza preciso).
        fd_set fs;
        FD_ZERO(&fs);
        FD_SET(s, &fs);
        timeval tv = { 0, 5000 };
        int n = 0;
        if (select(0, &fs, nullptr, nullptr, &tv) > 0) n = recv(s, reinterpret_cast<char *>(b.data()), int(b.size()), 0);
        ora = adesso();
        const uint8_t *p = b.data();
        if (n >= 8 && (u16(p) & 0x7fff) == n && xor7(p) == p[7] &&
            (p[6] == 0 || u16(p + 2) == sessione || !risposto)) {
            if (p[6] == 0) {
                if (!risposto) cambia([](Statistiche &x) { x.pronto = true; });   // i goggles rispondono: si può accendere la O4
                risposto = true;
            } else if (p[6] == 2 && n > 0x14) {
                const uint16_t seq = u16(p + 4) & 0xfff8;       // bit bassi = ritrasmissione
                if (!atteso) atteso = seq;
                if (dopo(seq, *atteso) && !inAnticipo.count(seq)) {
                    inAnticipo.emplace(seq, std::make_pair(ora, Dati(p + 0x14, p + n)));
                    if (dopo(seq, fine)) fine = seq;
                }
            }
        }
        while (atteso && !inAnticipo.empty()) {
            const uint16_t a = *atteso;
            const auto i = inAnticipo.find(a);
            if (i != inAnticipo.end()) {
                const size_t q = i->second.second.size();
                metti(std::move(i->second.second), i->second.first);
                inAnticipo.erase(i);
                inizio = a; ultimoVideo = ora;
                atteso = uint16_t(a + 8);
                cambia([q](Statistiche &x) { x.stato = Stato::video; x.byte += q; x.ricevuti++; });
            } else {
                double primo = ora;
                for (const auto &x : inAnticipo) primo = std::min(primo, x.second.first);
                if (ora - primo <= kAttesaBuco) break;
                atteso = uint16_t(a + 8);
                cambia([](Statistiche &x) { x.persi++; });
            }
        }
        if (ora - ultimaConferma >= 0.025) {
            auto c = kConferma;
            c[8] = uint8_t(inizio); c[9] = uint8_t(inizio >> 8);
            c[10] = uint8_t(fine); c[11] = uint8_t(fine >> 8);
            manda(completa(c, sessione));
            ultimaConferma = ora;
        }
        if (!atteso && ora - ultimoAvvio > 1) {
            manda(completa(kAvvio, sessione));
            ultimoAvvio = ora;
        }
    }
}

