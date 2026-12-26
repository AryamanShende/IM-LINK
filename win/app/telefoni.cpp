#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <wincodec.h>
#include <objbase.h>
#include "telefoni.h"
#include "tempo.h"
#include <algorithm>
#include <cstring>
extern "C" {
#include <libavutil/frame.h>
}

namespace {
constexpr int kPortaBase = 8080, kLarghezza = 960;   // come il Mac dal 26 dic: qualità rialzata (i disturbi erano radio, non di peso)
constexpr double kFpsMax = 30, kQualita = 0.6;

/// Pagina per il telefono: video a tutto schermo, si ricollega da sola se il PC sparisce un momento (come il Mac).
const char kPagina[] = R"(<!DOCTYPE html>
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
)";

bool mandaTutto(SOCKET c, const char *p, size_t n) {
    while (n > 0) {
        const int k = send(c, p, int(std::min<size_t>(n, 1 << 20)), 0);
        if (k <= 0) return false;
        p += k; n -= size_t(k);
    }
    return true;
}

void rispondi(SOCKET c, const char *stato, const char *tipo, const std::string &corpo) {
    const std::string h = std::string("HTTP/1.1 ") + stato + "\r\nContent-Type: " + tipo + "\r\nContent-Length: " + std::to_string(corpo.size()) +
                          "\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
    if (mandaTutto(c, h.data(), h.size())) mandaTutto(c, corpo.data(), corpo.size());
}

/// NV12 o YUV 4:2:0 planare (BT.709, gamma video) → BGR 24 bit, ridotta a larghezza ≤ kLarghezza.
/// Planare: le immagini rivedute, decodificate dal replay.
std::vector<uint8_t> bgr(const AVFrame *f, int &w, int &h, int &passo) {
    const double k = std::min(1.0, double(kLarghezza) / std::max(1, f->width));
    w = std::max(2, int(f->width * k)) & ~1;
    h = std::max(2, int(f->height * k)) & ~1;
    passo = (w * 3 + 3) & ~3;
    const bool nv12 = f->format == 23 /* AV_PIX_FMT_NV12 */;
    std::vector<uint8_t> o(size_t(passo) * h);
    auto c8 = [](int v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); };
    for (int y = 0; y < h; y++) {
        const int sy = std::min(f->height - 1, int(y / k));
        const uint8_t *ry = f->data[0] + ptrdiff_t(sy) * f->linesize[0];
        const uint8_t *rc = f->data[1] + ptrdiff_t(sy / 2) * f->linesize[1];
        const uint8_t *rv = nv12 ? nullptr : f->data[2] + ptrdiff_t(sy / 2) * f->linesize[2];
        uint8_t *d = o.data() + size_t(y) * passo;
        for (int x = 0; x < w; x++) {
            const int sx = std::min(f->width - 1, int(x / k));
            const int Y = (ry[sx] - 16) * 298, U = (nv12 ? rc[(sx & ~1)] : rc[sx / 2]) - 128, V = (nv12 ? rc[(sx & ~1) + 1] : rv[sx / 2]) - 128;
            d[3 * x + 0] = c8((Y + 541 * U + 128) >> 8);
            d[3 * x + 1] = c8((Y - 55 * U - 136 * V + 128) >> 8);
            d[3 * x + 2] = c8((Y + 459 * V + 128) >> 8);
        }
    }
    return o;
}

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

void Telefoni::accendi() {
    if (acceso_) return;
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
        a.sin_addr.s_addr = htonl(INADDR_ANY);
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
    { std::lock_guard<std::mutex> l(m_); jpeg_.clear(); }
    cambiato();
}

std::string Telefoni::indirizzo() const {
    const int p = porta_;
    if (!acceso_ || p == 0) return {};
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
    IWICImagingFactory *wic = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
    for (;;) {
        AVFrame *f = nullptr;
        {
            std::unique_lock<std::mutex> l(m_);
            cv_.wait(l, [&] { return !acceso_ || daFare_; });
            if (!acceso_) break;
            f = daFare_; daFare_ = nullptr;
        }
        int w = 0, h = 0, passo = 0;
        std::vector<uint8_t> j;
        if (wic) { const std::vector<uint8_t> px = bgr(f, w, h, passo); j = jpeg(wic, px, w, h, passo); }
        av_frame_free(&f);
        if (j.empty()) continue;
        std::lock_guard<std::mutex> l(m_);
        jpeg_ = std::move(j);
        numero_++;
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
    char b[8192];
    const int n = recv(c, b, sizeof b - 1, 0);
    std::string via;
    if (n > 0) {
        b[n] = 0;
        const std::string r(b);
        if (r.rfind("GET ", 0) == 0) via = r.substr(4, r.find(' ', 4) - 4);
        else if (n > 0) via = "!";
    }
    via = via.substr(0, via.find('?'));
    if (via == "!") rispondi(c, "405 Method Not Allowed", "text/plain", "GET only");
    else if (via == "/" || via == "/index.html") rispondi(c, "200 OK", "text/html; charset=utf-8", kPagina);
    else if (via == "/video") {
        const std::string h = "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=imlink\r\n"
                              "Cache-Control: no-cache, no-store, must-revalidate\r\nPragma: no-cache\r\nConnection: close\r\n\r\n";
        if (mandaTutto(c, h.data(), h.size())) {
            clienti_++;
            cambiato();
            uint64_t visto = 0;
            for (;;) {
                std::vector<uint8_t> j;
                {
                    std::unique_lock<std::mutex> l(m_);
                    cv_.wait_for(l, std::chrono::seconds(1), [&] { return !acceso_ || numero_ != visto; });
                    if (!acceso_) break;
                    if (numero_ == visto || jpeg_.empty()) continue;
                    visto = numero_;
                    j = jpeg_;
                }
                const std::string p = "--imlink\r\nContent-Type: image/jpeg\r\nContent-Length: " + std::to_string(j.size()) + "\r\n\r\n";
                if (!mandaTutto(c, p.data(), p.size()) || !mandaTutto(c, reinterpret_cast<const char *>(j.data()), j.size()) || !mandaTutto(c, "\r\n", 2)) break;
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
