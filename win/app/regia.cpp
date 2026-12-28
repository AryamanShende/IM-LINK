// Vista Regia, come mac/app/Regia.swift (MonitorRegia, Miniature, StrisciaReplay, TastoRegia, Regia).
#include "regia.h"
#include "colori.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include "osdgdi.h"
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixfmt.h>
}

using namespace Gdiplus;
using namespace osd::gdi;

namespace regia {
namespace {

const Color kAccento(255, STX_ACCENTO), kGiallo(255, 0xfe, 0xd4, 0x01);
Color grigio(int v, BYTE a = 255) { return Color(a, BYTE(v), BYTE(v), BYTE(v)); }

void tondo(GraphicsPath &p, RectF r, float raggio) {
    const float d = std::min({ 2 * raggio, r.Width, r.Height });
    if (d <= 0.5f) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}
void riempi(Graphics &g, RectF r, float raggio, Color c) {
    GraphicsPath p;
    tondo(p, r, raggio);
    SolidBrush b(c);
    g.FillPath(&b, &p);
}
void orla(Graphics &g, RectF r, float raggio, Color c, float spessore) {
    GraphicsPath p;
    tondo(p, r, raggio);
    Pen n(c, spessore);
    g.DrawPath(&n, &p);
}
RectF rf(const RECT &r) { return RectF(float(r.left), float(r.top), float(r.right - r.left), float(r.bottom - r.top)); }
RectF misura(Graphics &g, const std::wstring &t, const Font &f) {
    RectF m;
    StringFormat sf(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    g.MeasureString(t.c_str(), INT(t.size()), &f, PointF(0, 0), &sf, &m);
    return m;
}
void scrivi(Graphics &g, const std::wstring &t, const Font &f, float x, float y, Color c) {
    SolidBrush b(c);
    StringFormat sf(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    g.DrawString(t.c_str(), INT(t.size()), &f, PointF(x, y), &sf, &b);
}
/// Testo in un rettangolo, con i puntini se non ci sta.
void scriviIn(Graphics &g, const std::wstring &t, const Font &f, RectF r, Color c, bool destra = false) {
    SolidBrush b(c);
    StringFormat sf(StringFormatFlagsNoWrap);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    if (destra) sf.SetAlignment(StringAlignmentFar);
    g.DrawString(t.c_str(), INT(t.size()), &f, r, &sf, &b);
}
std::wstring formato(const wchar_t *f, double v) { wchar_t t[64]; swprintf(t, 64, f, v); return t; }

}  // namespace

// --- miniature

void Archivio::aggiungi(const AVFrame *f, double t) {
    {
        std::lock_guard<std::mutex> l(m_);
        if (t - ultima_ < 0.25 && t >= ultima_) return;  // 4 al secondo: bastano anche con lo zoom a 10 s
        ultima_ = t;
    }
    const bool nv12 = f->format == AV_PIX_FMT_NV12;
    if (!nv12 && f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) return;
    if (f->width < 4 || f->height < 4) return;
    auto m = std::make_shared<Miniatura>();
    m->t = t;
    m->w = 160;
    m->h = std::max(1, int(std::lround(160.0 * f->height / f->width)));
    m->px.resize(size_t(m->w) * m->h);
    const bool pieno = f->format == AV_PIX_FMT_YUVJ420P || f->color_range == AVCOL_RANGE_JPEG;
    for (int y = 0; y < m->h; y++) {
        const int sy = std::min(f->height - 2, int((y * 2 + 1) * int64_t(f->height) / (2 * m->h)));
        const uint8_t *r0 = f->data[0] + ptrdiff_t(sy) * f->linesize[0], *r1 = r0 + f->linesize[0];
        const uint8_t *c1 = f->data[1] + ptrdiff_t(sy / 2) * f->linesize[1];
        const uint8_t *c2 = nv12 ? nullptr : f->data[2] + ptrdiff_t(sy / 2) * f->linesize[2];
        for (int x = 0; x < m->w; x++) {
            const int sx = std::min(f->width - 2, int((x * 2 + 1) * int64_t(f->width) / (2 * m->w)));
            double Y = (r0[sx] + r0[sx + 1] + r1[sx] + r1[sx + 1]) / 4.0;
            double U = nv12 ? c1[(sx / 2) * 2] : c1[sx / 2], V = nv12 ? c1[(sx / 2) * 2 + 1] : c2[sx / 2];
            U -= 128; V -= 128;
            if (!pieno) { Y = (Y - 16) * 255 / 219; U *= 255.0 / 224; V *= 255.0 / 224; }
            auto a = [](double v) { return uint32_t(std::clamp(v, 0.0, 255.0) + 0.5); };   // BT.709
            m->px[size_t(y) * m->w + x] = 0xFF000000u | a(Y + 1.5748 * V) << 16 | a(Y - 0.1873 * U - 0.4681 * V) << 8 | a(Y + 1.8556 * U);
        }
    }
    std::lock_guard<std::mutex> l(m_);
    d_.push_back(std::move(m));
    while (!d_.empty() && t - d_.front()->t > kMemoria + 2) d_.pop_front();
}

Miniature Archivio::elenco() {
    std::lock_guard<std::mutex> l(m_);
    return Miniature(d_.begin(), d_.end());
}

void Archivio::svuota() {
    std::lock_guard<std::mutex> l(m_);
    d_.clear();
    ultima_ = -10;
}

// --- disposizione e velina

Posti disponi(int w, int h, int dpi) {
    auto k = [dpi](int v) { return MulDiv(v, dpi, 96); };
    Posti p;
    const int m = k(12), alto = k(10), th = k(16), tra = k(10);
    p.titolo = alto;
    const int bw = std::max(1, (w - 2 * m - tra) / 2);
    const int fisso = alto + th + k(5) + tra + k(104) + tra + k(72) + tra + k(16) + k(10);
    const int bh = std::max(k(40), std::min(bw * 3 / 4, h - fisso));   // 4:3 se c'è posto
    const int y0 = alto + th + k(5);
    p.raw = { m, y0, m + bw, y0 + bh };
    p.out = { w - m - bw, y0, w - m, y0 + bh };
    int y = y0 + bh + tra;
    p.striscia = { m, y, w - m, y + k(104) };
    y = p.striscia.bottom + tra;
    p.audio = { w - m - k(140), y, w - m, y + k(72) };
    const int tw = std::max<int>(1, (p.audio.left - tra - m - 3 * tra) / 4);
    for (int i = 0; i < 4; i++) p.tasti[i] = { m + i * (tw + tra), y, m + i * (tw + tra) + tw, y + k(72) };
    y += k(72) + tra;
    p.stato = { m + k(2), y, w - m, y + k(16) };
    return p;
}

const wchar_t *aiutoTasto(int i) {
    static const wchar_t *t[5] = {
        L"Start/stop recording",
        L"Save the last 10, 20, 30 or 60 seconds: pick it with the buttons on the strip. Shift+S (or SAVE CLIP on the strip) "
        L"saves only the blue box, at normal speed.",
        L"Slow-motion replay of the last seconds. Click or drag on the strip above to start from another point; drag the left "
        L"edge of the blue box to change the length.",
        L"Go live / end live (set it up in the Live tab)",
        L"Live stream audio: microphone and music",
    };
    return i >= 0 && i < 5 ? t[i] : nullptr;
}

Cartello disegna(const Dati &d, const Posti &p) {
    if (d.w < 1 || d.h < 1) return {};
    Bitmap b(d.w, d.h, PixelFormat32bppPARGB);
    {
        Graphics g(&b);
        const float k = d.dpi / 96.f;
        g.Clear(grigio(18));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        const FontFamily &mono = *famiglie().mono, &ui = *famiglie().ui;
        // buchi per i video (angoli tondi), poi il bordo sopra
        g.SetCompositingMode(CompositingModeSourceCopy);
        for (const RECT *r : { &p.raw, &p.out }) riempi(g, rf(*r), 6 * k, Color(0, 0, 0, 0));
        g.SetCompositingMode(CompositingModeSourceOver);
        const float sp = 2 * k;
        for (int i = 0; i < 2; i++) {
            RectF r = rf(i ? p.out : p.raw);
            r.Inflate(-sp / 2, -sp / 2);
            orla(g, r, 6 * k, i && d.bordo ? colore(d.bordoOut) : grigio(51), sp);
        }
        // titoli sopra i riquadri
        Font titolo(&mono, 11 * k, FontStyleBold, UnitPixel), nota(&mono, 11 * k, FontStyleRegular, UnitPixel);
        const float ty = float(p.titolo);
        struct { const RECT *r; const wchar_t *t; std::wstring n; } tit[2] = {
            { &p.raw, L"RAW", L"from the goggles \u00B7 lowest delay" }, { &p.out, L"OUTPUT", d.notaOut } };
        for (auto &x : tit) {
            scrivi(g, x.t, titolo, float(x.r->left) + 2 * k, ty, grigio(217));
            const float tw = misura(g, x.t, titolo).Width;
            scriviIn(g, x.n, nota, RectF(float(x.r->left) + tw + 12 * k, ty, float(x.r->right - x.r->left) - tw - 14 * k, 16 * k),
                     grigio(128), true);
        }
        // OSD nel riquadro Raw
        {
            GraphicsState s = g.Save();
            g.SetClip(rf(p.raw));
            angolo(g, d.rawAlto, float(p.raw.left) + 10 * k, float(p.raw.top) + 8 * k, false, false, d.dpi, d.pallino);
            angolo(g, d.rawBasso, float(p.raw.left) + 10 * k, float(p.raw.bottom) - 8 * k, false, true, d.dpi, 0);
            g.Restore(s);
        }
        // tally sull'Output: PROGRAM, ON AIR, REC, SLOW-MO
        if (!d.tally.empty()) {
            const std::wstring t = L" " + d.tally + L" ";
            const RectF m = misura(g, t, titolo);
            const RectF r(float(p.out.left) + 10 * k, float(p.out.top) + 8 * k, m.Width, m.Height);
            riempi(g, r, 3 * k, colore(d.tallyFondo, d.tallyAlfa));
            scrivi(g, t, titolo, r.X, r.Y, colore(d.tallyTesto));
        }
        // tasti grandi
        Font nome(&ui, 17 * k, FontStyleBold, UnitPixel), tasto(&mono, 10.5f * k, FontStyleBold, UnitPixel),
            sotto(&mono, 11.5f * k, FontStyleRegular, UnitPixel);
        for (int i = 0; i < 4; i++) {
            const Tasto &t = d.tasti[i];
            const RectF r = rf(p.tasti[i]);
            const BYTE a = t.abilitato ? 255 : 102;
            auto mescola = [&](int c) { return BYTE(c * 0.22 + 20 * 0.78); };
            const Color fondo = t.luce ? Color(a, mescola(GetRValue(t.acceso)), mescola(GetGValue(t.acceso)), mescola(GetBValue(t.acceso)))
                                       : grigio(38, a);
            riempi(g, r, 9 * k, fondo);
            RectF ro = r;
            ro.Inflate(-0.5f, -0.5f);
            orla(g, ro, 9 * k, t.luce ? colore(t.acceso, a) : grigio(61, a), 1);
            scrivi(g, t.nome, nome, r.X + 12 * k, r.Y + 9 * k, t.luce ? colore(t.acceso, a) : grigio(237, a));
            const std::wstring kt = L" " + t.tasto + L" ";
            const RectF mk = misura(g, kt, tasto);
            const RectF rk(r.X + r.Width - 10 * k - mk.Width, r.Y + 12 * k, mk.Width, mk.Height);
            orla(g, rk, 4 * k, Color(BYTE(a * 0.2f), 255, 255, 255), 1);
            scrivi(g, kt, tasto, rk.X, rk.Y, grigio(153, a));
            scriviIn(g, t.stato, sotto, RectF(r.X + 12 * k, r.Y + 42 * k, r.Width - 22 * k, 18 * k), t.luce ? grigio(217, a) : grigio(140, a));
        }
        // livello audio della diretta
        {
            const RectF r = rf(p.audio);
            riempi(g, r, 9 * k, grigio(28));
            Font et(&mono, 10.5f * k, FontStyleBold, UnitPixel);
            scrivi(g, L"AUDIO", et, r.X + 12 * k, r.Y + 20 * k, grigio(128));
            const RectF fondo(r.X + 12 * k, r.Y + 40 * k, 116 * k, 10 * k);
            riempi(g, fondo, 3 * k, grigio(51));
            const float v = std::clamp(d.audio, 0, 100) / 100.f;
            if (v > 0) {
                const Color c = v >= 0.97f ? Color(255, 255, 69, 58) : v >= 0.8f ? kGiallo : Color(255, 52, 199, 89);
                riempi(g, RectF(fondo.X, fondo.Y, fondo.Width * v, fondo.Height), 3 * k, c);
            }
        }
        // riga di stato
        scriviIn(g, d.stato, sotto, rf(p.stato), grigio(140));
        // messaggio del momento, come nell'OSD
        if (!d.avviso.empty()) {
            Font f(&ui, 15 * k, FontStyleBold, UnitPixel);
            StringFormat sf(StringFormatFlagsNoWrap);
            sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
            sf.SetTrimming(StringTrimmingEllipsisCharacter);
            const RectF m = misura(g, d.avviso, f);
            const float w = std::min(m.Width + 24 * k, float(d.w) - 28 * k), h = 26 * k;
            RectF r((float(d.w) - w) / 2, float(p.raw.top) + 36 * k, w, h);
            SolidBrush accento(kAccento), nero(Color(255, 0, 0, 0));
            g.FillRectangle(&accento, r);
            g.DrawString(d.avviso.c_str(), INT(d.avviso.size()), &f, r, &sf, &nero);
        }
    }
    return copia(b);
}

// --- striscia del replay

void Striscia::segna(double ora) { segni_.push_back(ora); }

double Striscia::x(double fa) const {
    return barra_.left + (vista - fa) / vista * double(barra_.right - barra_.left);
}
double Striscia::fa(int xx) const {
    const double w = std::max<double>(barra_.right - barra_.left, 1);
    return (1 - (xx - barra_.left) / w) * vista;
}
/// Il pezzo resta dentro la memoria e dentro quello che c'è.
double Striscia::limita(double s) const { return std::min(std::max(s, lungo), std::max(lungo, std::min(kMemoria, durata))); }
int Striscia::segnoVicino(int xx, double ora) const {
    int migliore = -1;
    double d = px(7) + 0.5;
    for (size_t i = 0; i < segni_.size(); i++) {
        const double q = std::fabs(x(ora - segni_[i]) - xx);
        if (q <= d) { d = q; migliore = int(i); }
    }
    return migliore;
}

static bool dentro(const RECT &r, int x, int y, int margine) {
    return x >= r.left - margine && x < r.right + margine && y >= r.top - margine && y < r.bottom + margine;
}

int Striscia::giu(int xx, int yy, double ora) {
    for (const auto &z : zoomR_)
        if (dentro(z.second, xx, yy, px(3))) { const bool c = vista != z.first; vista = z.first; return c ? zoom | ridisegna : niente; }
    for (const auto &f : fattR_)
        if (dentro(f.second, xx, yy, px(3))) { fattore = f.first; return sceltoFattore | ridisegna; }
    if (dentro(clipR_, xx, yy, px(3))) return durata >= 2 ? clip : niente;
    if (yy <= barra_.top - px(16)) return niente;
    if (const int i = segnoVicino(xx, ora); i >= 0) { presa_ = segnale; segnoI_ = size_t(i); x0_ = xx; return niente; }
    if (!attivo && std::fabs(xx - x(scelto)) <= px(8)) { presa_ = bordo; return niente; }
    presa_ = sposta;
    scelto = limita(fa(xx));
    return ridisegna;
}

int Striscia::trascina(int xx, int, double ora) {
    switch (presa_) {
    case bordo: {                                    // il bordo destro resta dov'è (di solito "adesso"): cambia la durata
        const double fine = scelto - lungo;
        const double nuovo = std::min(std::max(fa(xx), fine + 2), std::min(kMemoria, fine + 30));
        lungo = std::round(nuovo - fine);
        scelto = fine + lungo;
        return ridisegna;
    }
    case sposta: scelto = limita(fa(xx)); return ridisegna;
    case segnale:
        if (segnoI_ < segni_.size()) segni_[segnoI_] = ora - std::clamp(fa(xx), 0.0, std::min(kMemoria, durata));
        return ridisegna;
    default: return niente;
    }
}

int Striscia::su(int xx, int, double ora) {
    const Presa p = presa_;
    presa_ = nulla;
    switch (p) {
    case bordo: return sceltaDurata | ridisegna;
    case sposta: sceltaManuale = true; return ridisegna;   // sceglie solo il punto; lo slow-mo parte con SLOW-MO / M
    case segnale:                                    // clic senza spostarlo = slow-mo centrato sul segnalino
        if (std::abs(xx - x0_) < px(3) && segnoI_ < segni_.size()) { scelto = limita(ora - segni_[segnoI_] + lungo / 2); return slowmo | ridisegna; }
        return ridisegna;
    default: return niente;
    }
}

int Striscia::destro(int xx, int, double ora) {
    if (const int i = segnoVicino(xx, ora); i >= 0) { segni_.erase(segni_.begin() + i); return ridisegna; }
    return niente;
}

int Striscia::rotella(int scatti) {
    if (scatti == 0) return niente;
    int i = 3;
    for (int j = 0; j < 4; j++) if (std::fabs(kZoom[j] - vista) < 0.5) i = j;
    const int n = std::clamp(i + (scatti > 0 ? -1 : 1), 0, 3);
    if (n == i) return niente;
    vista = kZoom[n];
    return zoom | ridisegna;
}

bool Striscia::maniglia(int xx, int yy) const {
    return !attivo && std::fabs(xx - x(scelto)) <= px(8) && yy >= barra_.top - px(4) && yy < barra_.bottom + px(4);
}

bool Striscia::tastino(int xx, int yy) const {
    for (const auto &z : zoomR_) if (dentro(z.second, xx, yy, 0)) return true;
    for (const auto &f : fattR_) if (dentro(f.second, xx, yy, 0)) return true;
    return dentro(clipR_, xx, yy, 0);
}

const wchar_t *Striscia::aiuto(int xx, int yy) const {
    for (const auto &z : zoomR_)
        if (dentro(z.second, xx, yy, 0)) return L"Zoom of the strip, and how many seconds S saves (10, 20, 30 or 60)";
    for (const auto &f : fattR_)
        if (dentro(f.second, xx, yy, 0)) return L"Slow-mo speed: at 100 fps the video can go 4\u00D7 slower and stay smooth";
    if (dentro(clipR_, xx, yy, 0)) return L"Save only the blue box, at normal speed (Shift+S)";
    if (yy > barra_.top - px(16))
        return L"Click or drag: slow-mo from that point. Drag the left edge of the blue box: length (2\u201330 s). "
               L"B marks a moment: click the white flag for slow-mo, drag it to move it, right-click removes it. Mouse wheel: zoom.";
    return nullptr;
}

Cartello Striscia::disegna(int w, int h, int dpi, const Miniature &mini, double ora) {
    dpi_ = dpi;
    segni_.erase(std::remove_if(segni_.begin(), segni_.end(), [ora](double s) { return ora - s > kMemoria; }), segni_.end());
    if (w < 1 || h < 1) return {};
    const float k = dpi / 96.f;
    Bitmap b(w, h, PixelFormat32bppPARGB);
    {
        Graphics g(&b);
        g.Clear(grigio(18));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        const FontFamily &mono = *famiglie().mono;
        Font titolo(&mono, 11 * k, FontStyleBold, UnitPixel), piccolo(&mono, 10.5f * k, FontStyleBold, UnitPixel),
            fNota(&mono, 11 * k, FontStyleRegular, UnitPixel), fTempo(&mono, 10 * k, FontStyleRegular, UnitPixel);
        const RectF bb(1, 1, float(w - 2), float(h - 2));
        riempi(g, bb, 8 * k, grigio(28));
        barra_ = { px(11), px(34), w - px(11), px(34) + px(40) };
        const RectF br = rf(barra_);
        const double bw = br.Width;
        const std::wstring tit = formato(L"REPLAY \u00B7 LAST %.0f s", std::min(vista, kMemoria));   // = quanto salva S
        scrivi(g, tit, titolo, 11 * k, 7 * k, grigio(217));
        // tasti: zoom, 2×/4×, SAVE CLIP
        float x0 = 11 * k + misura(g, tit, titolo).Width + 18 * k;
        zoomR_.clear(); fattR_.clear();
        auto tastini = [&](const std::vector<double> &valori, const wchar_t *fmt, double scelta, std::vector<std::pair<double, RECT>> &dove) {
            for (double v : valori) {
                const std::wstring t = formato(fmt, v);
                const float tw = misura(g, t, piccolo).Width;
                const RECT r = { LONG(x0), px(5), LONG(x0 + tw + 10 * k), px(5) + px(17) };
                dove.push_back({ v, r });
                const bool su = std::fabs(v - scelta) < 0.5;
                riempi(g, rf(r), 4 * k, su ? kAccento : grigio(51));
                scrivi(g, t, piccolo, float(r.left) + 5 * k, float(r.top) + 1.5f * k, su ? Color(255, 0, 0, 0) : grigio(179));
                x0 += tw + 14 * k;
            }
        };
        tastini(std::vector<double>(kZoom, kZoom + 4), L"%.0f s", vista, zoomR_);
        if (fattori.size() > 1) { x0 += 2 * k; tastini(fattori, L"%.0f\u00D7", fattore, fattR_); }
        {
            x0 += 2 * k;
            const std::wstring t = L"SAVE CLIP Shift+S";
            const float tw = misura(g, t, piccolo).Width;
            clipR_ = { LONG(x0), px(5), LONG(x0 + tw + 12 * k), px(5) + px(17) };
            const Color c = durata >= 2 ? kAccento : Color(89, STX_ACCENTO);
            RectF r = rf(clipR_);
            r.Inflate(-0.5f, -0.5f);
            orla(g, r, 4 * k, c, 1);
            scrivi(g, t, piccolo, float(clipR_.left) + 6 * k, float(clipR_.top) + 1.5f * k, c);
        }
        // nota a destra: la più lunga che ci sta
        {
            std::vector<std::wstring> note;
            wchar_t t[160];
            if (attivo) note = { L"on air: slow-mo replay" };
            else if (durata < 2) note = { L"filling\u2026" };
            else {
                swprintf(t, 160, L"slow-mo %.0f s %.0f\u00D7 \u00B7 B marks \u00B7 drag the left edge: length", lungo, fattore); note.push_back(t);
                swprintf(t, 160, L"slow-mo %.0f s %.0f\u00D7 \u00B7 B marks", lungo, fattore); note.push_back(t);
                swprintf(t, 160, L"slow-mo %.0f s %.0f\u00D7", lungo, fattore); note.push_back(t);
                swprintf(t, 160, L"%.0f s %.0f\u00D7", lungo, fattore); note.push_back(t);
            }
            for (const std::wstring &n : note) {
                const float nw = misura(g, n, fNota).Width;
                if (nw < float(w) - 1 - 20 * k - float(clipR_.right)) {
                    scrivi(g, n, fNota, float(w) - 11 * k - nw, 7 * k, attivo ? kAccento : grigio(128));
                    break;
                }
            }
        }
        // fondo della barra: vuoto dove la memoria non arriva ancora
        riempi(g, br, 3 * k, grigio(36));
        // miniature: la barra è divisa in caselle larghe quanto una miniatura 4:3; in ognuna quella più vicina
        const double visibile = std::min(durata, vista);
        if (visibile > 0 && !mini.empty()) {
            GraphicsState s = g.Save();
            GraphicsPath clipBarra;
            tondo(clipBarra, br, 3 * k);
            g.SetClip(&clipBarra);
            g.SetInterpolationMode(InterpolationModeBilinear);
            const double hh = br.Height, wi = hh * 4 / 3;
            const int n = std::max(1, int(bw / wi));
            const double cw = bw / n;
            size_t j = 0;
            for (int c = 0; c < n; c++) {
                const double xc = br.X + c * cw;
                const double centro = (1 - (xc + cw / 2 - br.X) / bw) * vista;
                if (centro > visibile) continue;
                const double tc = ora - centro;
                while (j + 1 < mini.size() && std::fabs(mini[j + 1]->t - tc) <= std::fabs(mini[j]->t - tc)) j++;
                const Miniatura &m = *mini[j];
                if (std::fabs(m.t - tc) >= std::max(1.0, vista / n)) continue;
                const double iw = hh * m.w / std::max(m.h, 1);
                Bitmap im(m.w, m.h, m.w * 4, PixelFormat32bppRGB, reinterpret_cast<BYTE *>(const_cast<uint32_t *>(m.px.data())));
                GraphicsState s2 = g.Save();
                g.IntersectClip(RectF(float(xc + 1), br.Y, float(std::max(cw - 2, 1.0)), br.Height));
                g.DrawImage(&im, RectF(float(xc + (cw - iw) / 2), br.Y, float(iw), br.Height));
                g.Restore(s2);
            }
            g.Restore(s);
        }
        // tacche sotto: una al secondo fino a 30 s, ogni 5 s a 60 s
        {
            SolidBrush t(grigio(89));
            const double passo = vista > 30 ? 5 : 1;
            for (double f = 0; f <= vista + 0.01; f += passo) {
                const bool dieci = std::fmod(f, 10) < 0.01;
                g.FillRectangle(&t, RectF(float(x(f)) - 0.5f, br.Y + br.Height + 1, 1, (dieci ? 5 : 3) * k));
            }
        }
        // pezzo dello slow-mo (anche se in parte fuori dallo zoom)
        {
            GraphicsState s = g.Save();
            g.SetClip(RectF(br.X - 4 * k, 0, br.Width + 8 * k, float(h)));
            const RectF sel(float(x(scelto)), br.Y - 3 * k, float(lungo / vista * bw), br.Height + 6 * k);
            riempi(g, sel, 3 * k, Color(attivo ? 77 : 38, STX_ACCENTO));
            orla(g, sel, 3 * k, kAccento, 2 * k);
            riempi(g, RectF(sel.X - 3 * k, sel.Y + sel.Height / 2 - 9 * k, 6 * k, 18 * k), 2 * k, kAccento);
            g.Restore(s);
        }
        // segnalini bianchi: linea sulla barra e bandierina sopra
        {
            SolidBrush bianco(Color(255, 255, 255, 255));
            for (double s : segni_) {
                const double f = ora - s;
                if (f < 0 || f > visibile) continue;
                const float xx = float(x(f));
                g.FillRectangle(&bianco, RectF(xx - 1 * k, br.Y, 2 * k, br.Height));
                const PointF tri[3] = { PointF(xx - 6 * k, br.Y - 12 * k), PointF(xx + 6 * k, br.Y - 12 * k), PointF(xx, br.Y - 2 * k) };
                g.FillPolygon(&bianco, tri, 3);
            }
            // adesso
            g.FillRectangle(&bianco, RectF(br.X + br.Width - 1 * k, br.Y - 5 * k, 2 * k, br.Height + 10 * k));
        }
        // etichette a valori tondi: 10 s → ogni 5, 20 e 30 s → ogni 10, 60 s → ogni 20
        {
            const double ogni = vista <= 10 ? 5 : vista <= 30 ? 10 : 20;
            for (double fe = vista; fe >= -0.01; fe -= ogni) {
                const std::wstring t = fe < 0.5 ? std::wstring(L"now") : formato(L"-%.0f s", fe);
                const float tw = misura(g, t, fTempo).Width, xx = float(x(fe));
                const float sx = fe == vista ? xx : fe < 0.5 ? xx - tw : xx - tw / 2;
                scrivi(g, t, fTempo, sx, br.Y + br.Height + 7 * k, grigio(107));
            }
        }
    }
    return copia(b);
}

}  // namespace regia
