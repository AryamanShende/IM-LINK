#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <wincodec.h>
#include <objbase.h>
#include "telefoni.h"
#include "colori.h"
#include "tempo.h"
#include <algorithm>
#include <cstring>
extern "C" {
#include <libavutil/frame.h>
}

namespace {
constexpr int kPortaBase = Telefoni::kPorta;
constexpr int kLarghezza = 1920;                         // di fatto la misura originale: ridurre costa più che codificare tutto
constexpr double kFpsMax = 60, kQualita = 0.75;          // 60: il video a 30 fps passa tutto anche se arriva un po' irregolare

/// Pagina per il telefono: video a tutto schermo, si ricollega da sola se il PC sparisce un momento (come il Mac).
const char kPagina[] = R"(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="apple-mobile-web-app-capable" content="yes"><meta name="theme-color" content="#000000">
<title>STX Link live</title>
<style>
html,body{margin:0;height:100%;background:#000;color:#5aa7ff;font:600 14px -apple-system,system-ui,sans-serif;overflow:hidden}
#v{position:fixed;inset:0;width:100%;height:100%;object-fit:contain;background:#000}
#s{position:fixed;left:0;right:0;top:45%;text-align:center;opacity:.9}
#b{position:fixed;left:12px;top:calc(env(safe-area-inset-top) + 10px);font-size:12px;letter-spacing:.08em;opacity:.75;pointer-events:none}
</style></head><body>
<img id="v" alt=""><div id="s">Connecting to STX Link…</div><div id="b">STX Link · LIVE</div>
<script>
var v=document.getElementById('v'),s=document.getElementById('s'),t;
function go(){s.style.display='block';s.textContent='Connecting to STX Link…';v.src='/video?'+Date.now();}
v.onload=function(){s.style.display='none';};
v.onerror=function(){s.style.display='block';s.textContent='STX Link is not sharing. Retrying…';clearTimeout(t);t=setTimeout(go,2000);};
document.addEventListener('visibilitychange',function(){if(!document.hidden)go();});
v.onclick=function(){var e=document.documentElement;(e.requestFullscreen||e.webkitRequestFullscreen||function(){}).call(e);};
go();
</script></body></html>
)";

bool mandaTutto(SOCKET c, const char *p, size_t n) {
    while (n > 0) {
        const int k = send(c, p, int(std::min<size_t>(n, 1 << 20)), 0);
        if (k <= 0) return false;
        p += k; n -= size_t(k);
    }
    return true;
}

/// Valore di un'intestazione della richiesta (nome in minuscolo), vuoto se manca.
std::string intestazione(const std::string &r, const std::string &nome) {
    size_t i = r.find("\r\n");
    while (i != std::string::npos && i + 2 < r.size()) {
        const size_t da = i + 2, fine = r.find("\r\n", da), dp = r.find(':', da);
        if (fine == std::string::npos || fine == da) break;
        if (dp != std::string::npos && dp < fine) {
            std::string k = r.substr(da, dp - da);
            for (char &x : k) x = char(tolower(static_cast<unsigned char>(x)));
            if (k == nome) {
                const size_t v = r.find_first_not_of(' ', dp + 1);
                return v < fine ? r.substr(v, fine - v) : std::string();
            }
        }
        i = fine;
    }
    return {};
}

/// Un programma con l'interfaccia web (SISNET) può leggere il video solo se glielo si permette. Si dice di sì ai programmi
/// di questo PC, non a un sito qualunque aperto nel browser.
std::string permessi(const std::string &origine) {
    bool ok = false;
    for (const char *s : { "tauri://localhost", "http://tauri.localhost", "https://tauri.localhost", "http://localhost", "https://localhost",
                           "http://127.0.0.1", "https://127.0.0.1" }) {
        const size_t n = std::strlen(s);
        if (origine.compare(0, n, s) == 0 && (origine.size() == n || origine[n] == ':')) ok = true;
    }
    if (!ok) return {};
    return "Access-Control-Allow-Origin: " + origine + "\r\nVary: Origin\r\nAccess-Control-Allow-Methods: GET, HEAD, OPTIONS\r\n"
           "Access-Control-Allow-Headers: *\r\nAccess-Control-Allow-Private-Network: true\r\n";
}

/// Cartello mandato finché i goggles non danno video: chi si collega vede subito qualcosa, non un errore.
void cartelloAttesa(std::vector<uint8_t> &px, int &w, int &h, int &passo) {
    w = 1440; h = 1080; passo = w * 3;
    px.assign(size_t(passo) * size_t(h), 0);
    BITMAPINFO bi = {};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 24, BI_RGB, 0, 0, 0, 0, 0 };
    void *p = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
    if (b) {
        HGDIOBJ v = SelectObject(dc, b);
        SetBkMode(dc, TRANSPARENT);
        auto scrivi = [&](const wchar_t *t, int y, int alto, int peso, COLORREF c) {
            HFONT f = CreateFontW(-alto, 0, 0, 0, peso, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
            HGDIOBJ vf = SelectObject(dc, f);
            SetTextColor(dc, c);
            RECT r = { 0, y, w, y + alto * 2 };
            DrawTextW(dc, t, -1, &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, vf);
            DeleteObject(f);
        };
        scrivi(L"Connected to STX Link", 440, 64, FW_BOLD, kAccentoGdi);
        scrivi(L"Waiting for video from the goggles", 550, 44, FW_NORMAL, RGB(235, 235, 235));
        GdiFlush();
        std::memcpy(px.data(), p, px.size());
        SelectObject(dc, v);
        DeleteObject(b);
    }
    DeleteDC(dc);
}

void rispondi(SOCKET c, const char *stato, const char *tipo, const std::string &corpo) {
    const std::string h = std::string("HTTP/1.1 ") + stato + "\r\nContent-Type: " + tipo + "\r\nContent-Length: " + std::to_string(corpo.size()) +
                          "\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
    if (mandaTutto(c, h.data(), h.size())) mandaTutto(c, corpo.data(), corpo.size());
}

/// NV12 o YUV 4:2:0 planare (BT.709) → BGR 24 bit, ridotta a larghezza ≤ kLarghezza con interpolazione bilineare.
/// Il colore si calcola a metà risoluzione: la JPEG lo dimezza comunque.
class Riduttore {
public:
    std::vector<uint8_t> px;
    int w = 0, h = 0, passo = 0;
    void riduci(const AVFrame *f) {
        prepara(f->width, f->height);
        const bool nv12 = f->format == 23 /* AV_PIX_FMT_NV12 */;
        const bool pieno = f->format == 12 /* YUVJ420P */ || f->color_range == 2 /* AVCOL_RANGE_JPEG */;   // valori 0-255 invece di 16-235
        const int kY = pieno ? 256 : 298, zero = pieno ? 0 : 16, rV = pieno ? 403 : 459, gU = pieno ? 48 : 55, gV = pieno ? 120 : 136,
                  bU = pieno ? 475 : 541;
        for (int y = 0; y < h; y++) {
            riga(f->data[0], f->linesize[0], sw_, py_[size_t(y)], px_, w, 1, y_.data());
            if (y % 2 == 0) {
                const Punto &p = cy_[size_t(y / 2)];
                if (nv12) {
                    riga(f->data[1], f->linesize[1], cw_, p, cx_, w / 2, 2, u_.data());
                    riga(f->data[1] + 1, f->linesize[1], cw_, p, cx_, w / 2, 2, v_.data());
                } else {
                    riga(f->data[1], f->linesize[1], cw_, p, cx_, w / 2, 1, u_.data());
                    riga(f->data[2], f->linesize[2], cw_, p, cx_, w / 2, 1, v_.data());
                }
                for (int x = 0; x < w / 2; x++) {        // la parte del colore, uguale per due punti e due righe
                    const int U = u_[size_t(x)] - 128, V = v_[size_t(x)] - 128;
                    const size_t c = size_t(x) * 2;
                    b_[c] = b_[c + 1] = bU * U + 128; g_[c] = g_[c + 1] = -gU * U - gV * V + 128; r_[c] = r_[c + 1] = rV * V + 128;
                }
            }
            // prima i tre colori separati (il compilatore usa le istruzioni vettoriali), poi si intrecciano
            componi(y_.data(), b_.data(), zero, kY, w, pb_.data());
            componi(y_.data(), g_.data(), zero, kY, w, pg_.data());
            componi(y_.data(), r_.data(), zero, kY, w, pr_.data());
            intreccia(pb_.data(), pg_.data(), pr_.data(), w, px.data() + size_t(y) * size_t(passo));
        }
    }

private:
    struct Punto { int a, b, q; };                       // i due campioni vicini e il peso del secondo (0…128)
    static void componi(const uint8_t *__restrict y, const int *__restrict c, int zero, int k, int n, uint8_t *__restrict o) {
        for (int x = 0; x < n; x++) o[x] = uint8_t(std::clamp(((y[x] - zero) * k + c[x]) >> 8, 0, 255));
    }
    static void intreccia(const uint8_t *__restrict b, const uint8_t *__restrict g, const uint8_t *__restrict r, int n, uint8_t *__restrict d) {
        for (int x = 0; x < n; x++) { d[3 * x] = b[x]; d[3 * x + 1] = g[x]; d[3 * x + 2] = r[x]; }
    }
    static std::vector<Punto> punti(int n, int da) {
        std::vector<Punto> p;
        for (int i = 0; i < n; i++) {
            const double s = std::clamp((i + 0.5) * da / n - 0.5, 0.0, double(da - 1));
            const int a = int(s);
            p.push_back({ a, std::min(a + 1, da - 1), int((s - a) * 128 + 0.5) });
        }
        return p;
    }
    void prepara(int sw, int sh) {
        if (sw == sw_ && sh == sh_) return;
        sw_ = sw; sh_ = sh; cw_ = (sw + 1) / 2;
        const double k = std::min(1.0, double(kLarghezza) / std::max(1, sw));
        w = std::max(2, int(sw * k + 0.5)) & ~1;
        h = std::max(2, int(sh * k + 0.5)) & ~1;
        passo = (w * 3 + 3) & ~3;
        px.assign(size_t(passo) * size_t(h), 0);
        px_ = punti(w, sw); py_ = punti(h, sh);
        cx_ = punti(w / 2, cw_); cy_ = punti(h / 2, (sh + 1) / 2);
        tmp_.resize(size_t(sw) + 2);
        y_.resize(size_t(w)); u_.resize(size_t(w)); v_.resize(size_t(w));
        b_.resize(size_t(w)); g_.resize(size_t(w)); r_.resize(size_t(w));
        pb_.resize(size_t(w)); pg_.resize(size_t(w)); pr_.resize(size_t(w));
    }
    /// Una riga d'uscita: prima fra due righe, poi fra due colonne. salto 2 = U e V alternati (NV12).
    void riga(const uint8_t *piano, int linea, int n, const Punto &p, const std::vector<Punto> &col, int m, int salto, uint8_t *o) {
        const uint8_t *r0 = piano + ptrdiff_t(p.a) * linea, *r1 = piano + ptrdiff_t(p.b) * linea;
        const int q = p.q;
        if (salto == 1 && q == 0 && m == n) { std::memcpy(o, r0, size_t(m)); return; }   // stessa misura: niente da calcolare
        uint8_t *t = tmp_.data();
        if (salto == 1) for (int x = 0; x < n; x++) t[x] = uint8_t((r0[x] * (128 - q) + r1[x] * q + 64) >> 7);
        else for (int x = 0; x < n; x++) t[x] = uint8_t((r0[2 * x] * (128 - q) + r1[2 * x] * q + 64) >> 7);
        if (m == n) { std::memcpy(o, t, size_t(m)); return; }
        for (int x = 0; x < m; x++) { const Punto &c = col[size_t(x)]; o[x] = uint8_t((t[c.a] * (128 - c.q) + t[c.b] * c.q + 64) >> 7); }
    }
    int sw_ = 0, sh_ = 0, cw_ = 0;
    std::vector<Punto> px_, py_, cx_, cy_;
    std::vector<uint8_t> tmp_, y_, u_, v_, pb_, pg_, pr_;
    std::vector<int> b_, g_, r_;
};

std::vector<uint8_t> jpeg(IWICImagingFactory *wic, const std::vector<uint8_t> &px, int w, int h, int passo) {
    std::vector<uint8_t> r;
    IStream *st = nullptr;
    IWICBitmapEncoder *enc = nullptr;
    IWICBitmapFrameEncode *fr = nullptr;
    IPropertyBag2 *pr = nullptr;
    if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &st)) && SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) &&
        SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, &pr))) {
        PROPBAG2 o = {};
        o.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4; v.fltVal = float(kQualita);
        pr->Write(1, &o, &v);
        WICPixelFormatGUID fm = GUID_WICPixelFormat24bppBGR;
        if (SUCCEEDED(fr->Initialize(pr)) && SUCCEEDED(fr->SetSize(UINT(w), UINT(h))) && SUCCEEDED(fr->SetPixelFormat(&fm)) &&
            IsEqualGUID(fm, GUID_WICPixelFormat24bppBGR) &&
            SUCCEEDED(fr->WritePixels(UINT(h), UINT(passo), UINT(px.size()), const_cast<BYTE *>(px.data()))) &&
            SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit())) {
            STATSTG s = {};
            LARGE_INTEGER zero = {};
            if (SUCCEEDED(st->Stat(&s, STATFLAG_NONAME)) && SUCCEEDED(st->Seek(zero, STREAM_SEEK_SET, nullptr))) {
                r.resize(size_t(s.cbSize.QuadPart));
                ULONG letti = 0;
                if (FAILED(st->Read(r.data(), ULONG(r.size()), &letti)) || letti != r.size()) r.clear();
            }
        }
    }
    if (pr) pr->Release();
    if (fr) fr->Release();
    if (enc) enc->Release();
    if (st) st->Release();
    return r;
}
}  // namespace

void Telefoni::accendi(bool rete) {
    if (acceso_) return;
    rete_ = rete;
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    { std::lock_guard<std::mutex> l(m_); errore_.clear(); }
    SOCKET s = INVALID_SOCKET;
    int p = kPortaBase;
    for (; p < kPortaBase + 10; p++) {               // porta occupata: le successive, fino a 8089
        s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) break;
        BOOL si = TRUE;
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&si), sizeof si);
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_port = htons(u_short(p));
        a.sin_addr.s_addr = htonl(rete ? INADDR_ANY : INADDR_LOOPBACK)   /* senza rete: solo questo PC, il firewall non chiede niente */;
        if (bind(s, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0 && listen(s, 8) == 0) break;
        closesocket(s);
        s = INVALID_SOCKET;
    }
    if (s == INVALID_SOCKET) {
        std::lock_guard<std::mutex> l(m_);
        errore_ = "no free port (8080-8089)";
        acceso_ = true;                              // accesa ma senza porta: il pannello dice perché
        cambiato();
        return;
    }
    {
        std::lock_guard<std::mutex> l(m_);
        ascolto_ = uintptr_t(s);
        vivi_ += 2;
    }
    porta_ = p;
    acceso_ = true;
    std::thread([this, s] { ascolta(uintptr_t(s)); }).detach();
    std::thread([this] { codifica(); }).detach();
    cambiato();
}

void Telefoni::spegni() {
    if (!acceso_) return;
    acceso_ = false;
    {
        std::lock_guard<std::mutex> l(m_);
        if (ascolto_ != ~uintptr_t(0)) closesocket(SOCKET(ascolto_));
        ascolto_ = ~uintptr_t(0);
        for (uintptr_t c : aperti_) shutdown(SOCKET(c), SD_BOTH);
        if (daFare_) av_frame_free(&daFare_);
    }
    cv_.notify_all();
    for (int i = 0; i < 300; i++) {                  // i thread usano this: si aspetta che escano (al massimo 3 s)
        { std::lock_guard<std::mutex> l(m_); if (vivi_ == 0) break; }
        Sleep(10);
    }
    porta_ = 0;
    { std::lock_guard<std::mutex> l(m_); jpeg_.reset(); }
    cambiato();
}

/// Se 8080 era occupata si riprova: appena si libera, e se nessuno sta guardando, ci si sposta lì.
void Telefoni::riprova() {
    if (!acceso_ || porta_ == kPortaBase || clienti_ > 0) return;
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return;
    BOOL si = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char *>(&si), sizeof si);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(kPortaBase);
    a.sin_addr.s_addr = htonl(rete_ ? INADDR_ANY : INADDR_LOOPBACK);
    const bool libera = bind(s, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0;
    closesocket(s);
    if (!libera) return;
    spegni();
    accendi(rete_);
}

Telefoni::Tempi Telefoni::tempi() const {
    std::lock_guard<std::mutex> l(m_);
    Tempi t = tempi_;
    if (adesso() - ultima_ > 2) t.fps = 0;
    return t;
}

std::string Telefoni::indirizzo() const {
    const int p = porta_;
    if (!acceso_ || p == 0) return {};
    if (!rete_) return "http://127.0.0.1:" + std::to_string(p);
    ULONG n = 16 << 10;
    std::vector<uint8_t> b(n);
    auto *a = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data());
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, a, &n) == ERROR_BUFFER_OVERFLOW) {
        b.resize(n);
        a = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(b.data());
    }
    if (GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, a, &n) != NO_ERROR) return {};
    // prima il Wi-Fi con un router, poi il cavo di rete, poi il resto; le reti dei goggles (192.168.42.x, 192.168.60.x),
    // dove non ci sono telefoni, per ultime
    std::string scelto;
    int peso = 99;
    for (auto *x = a; x; x = x->Next) {
        if (x->OperStatus != IfOperStatusUp || x->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto *u = x->FirstUnicastAddress; u; u = u->Next) {
            const auto *s = reinterpret_cast<const sockaddr_in *>(u->Address.lpSockaddr);
            if (s->sin_family != AF_INET) continue;
            const uint32_t ip = ntohl(s->sin_addr.s_addr);
            if ((ip >> 16) == 0xa9fe || (ip >> 24) == 127) continue;            // 169.254 = nessuna rete vera
            int q = x->IfType == IF_TYPE_IEEE80211 ? 0 : x->IfType == IF_TYPE_ETHERNET_CSMACD ? 2 : 4;
            if (!x->FirstGatewayAddress) q += 1;
            if ((ip & 0xffffff00) == 0xc0a82a00 || (ip & 0xffffff00) == 0xc0a83c00) q = 10;
            if (q < peso) {
                char t[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &s->sin_addr, t, sizeof t);
                peso = q; scelto = t;
            }
        }
    }
    if (scelto.empty()) return {};
    return "http://" + scelto + (p == 80 ? "" : ":" + std::to_string(p));
}

void Telefoni::aggiungi(const AVFrame *f) {
    if (!guarda() || !f || !f->buf[0] || (f->format != 23 /* NV12 */ && f->format != 0 /* YUV420P */ && f->format != 12 /* YUVJ420P */)) return;
    const double t = adesso();
    std::lock_guard<std::mutex> l(m_);
    if (t - ultima_ < 1 / kFpsMax - 0.004) return;
    ultima_ = t;
    if (daFare_) av_frame_free(&daFare_);           // il codificatore è indietro: si tiene solo la più nuova
    daFare_ = av_frame_clone(f);
    cv_.notify_all();
}

void Telefoni::codifica() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Riduttore rid;
    double prima = 0, passoMedio = 0;
    IWICImagingFactory *wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    if (wic) {
        std::vector<uint8_t> px;
        int w, h, passo;
        cartelloAttesa(px, w, h, passo);
        auto j = std::make_shared<const std::vector<uint8_t>>(jpeg(wic, px, w, h, passo));
        std::lock_guard<std::mutex> l(m_);
        if (!j->empty()) cartello_ = std::move(j);
        cv_.notify_all();
    }
    for (;;) {
        AVFrame *f = nullptr;
        double arrivo = 0;
        {
            std::unique_lock<std::mutex> l(m_);
            cv_.wait(l, [&] { return !acceso_ || daFare_; });
            if (!acceso_) break;
            f = daFare_; daFare_ = nullptr;
            arrivo = ultima_;
        }
        std::vector<uint8_t> j;
        const double t0 = adesso();
        double t1 = t0;
        if (wic) { rid.riduci(f); t1 = adesso(); j = jpeg(wic, rid.px, rid.w, rid.h, rid.passo); }
        const double t2 = adesso();
        av_frame_free(&f);
        if (j.empty()) continue;
        std::lock_guard<std::mutex> l(m_);
        jpeg_ = std::make_shared<const std::vector<uint8_t>>(std::move(j));
        numero_++;
        auto media = [](double &m, double v) { m = m == 0 ? v : m * 0.95 + v * 0.05; };
        tempi_.w = rid.w; tempi_.h = rid.h;
        media(tempi_.scala, t1 - t0); media(tempi_.codifica, t2 - t1); media(tempi_.totale, t2 - arrivo);
        if (prima > 0 && t2 - prima < 1) { media(passoMedio, t2 - prima); tempi_.fps = 1 / passoMedio; }
        prima = t2;
        if (misura) { misure.push_back({ t1 - t0, t2 - t1, t2 - arrivo, double(jpeg_->size()) }); }
        cv_.notify_all();
    }
    if (wic) wic->Release();
    CoUninitialize();
    std::lock_guard<std::mutex> l(m_);
    vivi_--;
}

void Telefoni::ascolta(uintptr_t s) {
    for (;;) {
        const SOCKET c = accept(SOCKET(s), nullptr, nullptr);
        if (c == INVALID_SOCKET) break;              // chiusa da spegni()
        std::lock_guard<std::mutex> l(m_);
        if (!acceso_) { closesocket(c); break; }
        aperti_.push_back(uintptr_t(c));
        vivi_++;
        std::thread([this, c] { servi(uintptr_t(c)); }).detach();
    }
    std::lock_guard<std::mutex> l(m_);
    vivi_--;
}

void Telefoni::servi(uintptr_t cc) {
    const SOCKET c = SOCKET(cc);
    DWORD ms = 5000;
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&ms), sizeof ms);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&ms), sizeof ms);
    BOOL subito = TRUE;                              // niente attesa di Nagle fra una parte e l'altra
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&subito), sizeof subito);
    int coda = 256 << 10;                            // circa un fotogramma: chi è lento ne salta, non li accumula
    setsockopt(c, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char *>(&coda), sizeof coda);
    char b[8192];
    const int n = recv(c, b, sizeof b - 1, 0);
    std::string via, extra;
    bool browser = false;                            // un <img> di un browser o di un programma web (SISNET)
    bool testa = false, prima = false;               // HEAD: solo le intestazioni; OPTIONS: "posso chiedere?"
    if (n > 0) {
        b[n] = 0;
        const std::string r(b);
        extra = permessi(intestazione(r, "origin"));
        browser = intestazione(r, "sec-fetch-dest") == "image";
        testa = r.rfind("HEAD ", 0) == 0;
        prima = r.rfind("OPTIONS ", 0) == 0;
        const size_t q = r.find(' ');
        if (r.rfind("GET ", 0) == 0 || testa || prima) via = r.substr(q + 1, r.find(' ', q + 1) - q - 1);
        else if (n > 0) via = "!";
    }
    via = via.substr(0, via.find('?'));
    if (via.size() > 1 && via.back() == '/') via.pop_back();
    if (prima) {
        const std::string h = "HTTP/1.1 204 No Content\r\n" + extra + "Allow: GET, HEAD, OPTIONS\r\nConnection: close\r\n\r\n";
        mandaTutto(c, h.data(), h.size());
    } else if (via == "!") rispondi(c, "405 Method Not Allowed", "text/plain", "GET only");
    else if (via == "/" || via == "/index.html") rispondi(c, "200 OK", "text/html; charset=utf-8", kPagina);
    else if (via == "/video") {
        const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=imlink\r\n" + extra +
                              "Cache-Control: no-cache, no-store, must-revalidate\r\nPragma: no-cache\r\nConnection: close\r\n\r\n" + (testa ? "" : browser ? "--imlink\r\nContent-Type: image/jpeg\r\n\r\n" : "--imlink\r\n");
        if (mandaTutto(c, h.data(), h.size()) && !testa) {
            clienti_++;
            cambiato();
            uint64_t visto;                          // si parte dalla prossima immagine, mai da una vecchia
            { std::lock_guard<std::mutex> l(m_); visto = numero_; }
            const double via0 = adesso();
            double ultima = via0, cartelloAl = -10;  // ultima immagine vera e ultimo cartello mandati
            for (;;) {
                std::shared_ptr<const std::vector<uint8_t>> j;
                {
                    std::unique_lock<std::mutex> l(m_);
                    cv_.wait_for(l, std::chrono::milliseconds(150), [&] { return !acceso_ || numero_ != visto; });
                    if (!acceso_) break;
                    const double ora = adesso();
                    if (numero_ != visto && jpeg_) {
                        visto = numero_;
                        j = jpeg_;
                        ultima = ora;
                    } else {
                        // niente video: subito all'inizio, poi dopo 2 s senza immagini, il cartello una volta al secondo.
                        // Meglio di un'immagine ferma che sembra dal vivo, e chi guarda non pensa che siamo spariti.
                        if (!cartello_ || ora - cartelloAl < 1 || (ora - ultima < 2 && ultima != via0)) continue;
                        cartelloAl = ora;
                        j = cartello_;
                    }
                }
                // Il separatore va subito dopo l'immagine, non prima della successiva: molti programmi mostrano una
                // parte solo quando vedono il separatore che la chiude, e resterebbero indietro di un fotogramma.
                // Chromium aspetta anche le intestazioni della parte dopo: a lui si mandano subito, senza la misura
                // (che non si sa ancora e che un <img> non usa).
                std::string p;
                if (!browser) p = "Content-Type: image/jpeg\r\nContent-Length: " + std::to_string(j->size()) + "\r\n\r\n";
                p.append(reinterpret_cast<const char *>(j->data()), j->size());
                p += browser ? "\r\n--imlink\r\nContent-Type: image/jpeg\r\n\r\n" : "\r\n--imlink\r\n";
                if (!mandaTutto(c, p.data(), p.size())) break;
            }
            clienti_--;
            cambiato();
        }
    } else if (n > 0) rispondi(c, "404 Not Found", "text/plain", via == "/favicon.ico" ? "" : "Not found");
    std::lock_guard<std::mutex> l(m_);
    aperti_.erase(std::remove(aperti_.begin(), aperti_.end(), cc), aperti_.end());
    closesocket(c);
    vivi_--;
}
