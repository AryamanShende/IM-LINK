// OSD e barra comandi, come mac/app/main.swift (Vista.righe, BottoneOSD): monospace bianco con ombra nera,
// la prima riga più grande; barra semitrasparente con i pulsanti e il loro tasto.
#include "osd.h"
#include "colori.h"
#include <algorithm>
#include <cstring>
#include "osdgdi.h"

using namespace Gdiplus;

namespace osd {
namespace gdi {

/// Famiglia di caratteri; se manca (per esempio in Wine) una di riserva: prima l'altra scelta, poi quella generica.
FontFamily *famiglia(const wchar_t *nome, bool mono) {
    FontFamily *f = new FontFamily(nome);
    if (!f->IsAvailable()) { delete f; f = new FontFamily(mono ? L"Courier New" : L"Arial"); }
    if (!f->IsAvailable()) { delete f; f = (mono ? FontFamily::GenericMonospace() : FontFamily::GenericSansSerif())->Clone(); }
    return f;
}
Famiglie::Famiglie() : mono(famiglia(L"Consolas", true)), ui(famiglia(L"Segoe UI", false)), simboli(famiglia(L"Segoe UI Symbol", false)) {}
const Famiglie &famiglie() { thread_local Famiglie f; return f; }   // GDI+ si usa da due thread (disegno e finestra)

Color colore(COLORREF c, BYTE a) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

Cartello copia(Bitmap &b) {
    Cartello c;
    const int w = int(b.GetWidth()), h = int(b.GetHeight());
    BitmapData d;
    Rect r(0, 0, w, h);
    if (b.LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &d) != Ok) return c;
    c.w = w; c.h = h;
    c.px.resize(size_t(w) * h);
    for (int y = 0; y < h; y++)
        std::memcpy(&c.px[size_t(y) * w], static_cast<uint8_t *>(d.Scan0) + size_t(y) * d.Stride, size_t(w) * 4);
    b.UnlockBits(&d);
    return c;
}

/// Testo con ombra nera (come NSShadow con raggio 3 del Mac: alone leggero e un po' più sotto).
void ombreggiato(Graphics &g, const std::wstring &t, const Font &f, RectF r, const StringFormat &sf, Color c) {
    static const float off[6][2] = { { 0, 1 }, { 0, 2 }, { -1, 1 }, { 1, 1 }, { -1, 0 }, { 1, 0 } };
    static const BYTE alfa[6] = { 210, 120, 90, 90, 70, 70 };
    for (int i = 0; i < 6; i++) {
        SolidBrush n(Color(alfa[i], 0, 0, 0));
        RectF q(r.X + off[i][0], r.Y + off[i][1], r.Width, r.Height);
        g.DrawString(t.c_str(), INT(t.size()), &f, q, &sf, &n);
    }
    SolidBrush b(c);
    g.DrawString(t.c_str(), INT(t.size()), &f, r, &sf, &b);
}

/// Righe di un angolo. destra: allineate a destra; basso: la prima riga in alto, l'ultima a y.
void angolo(Graphics &g, const std::vector<Riga> &r, float x, float y, bool destra, bool basso, int dpi, COLORREF pallino) {
    if (r.empty()) return;
    const float k = dpi / 96.f;
    const FontFamily &mono = *famiglie().mono;
    Font grande(&mono, 14 * k, FontStyleBold, UnitPixel), piccolo(&mono, 12.5f * k, FontStyleBold, UnitPixel);
    const float riga0 = 18 * k, riga = 16 * k;
    const float alto = riga0 + riga * float(r.size() - 1);
    float yy = basso ? y - alto : y;
    StringFormat sf(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    sf.SetAlignment(destra ? StringAlignmentFar : StringAlignmentNear);
    const float largo = 2000 * k;
    for (size_t i = 0; i < r.size(); i++) {
        const Font &f = i == 0 ? grande : piccolo;
        const float a = i == 0 ? riga0 : riga;
        RectF q(destra ? x - largo : x, yy, largo, a);
        std::wstring t = r[i].t;
        if (i == 0 && pallino && !t.empty() && t[0] == L'\u25CF' && !destra) {
            // il pallino prende il colore dello stato, il resto della riga resta del suo colore
            RectF misura;
            g.MeasureString(L"\u25CF", 1, &f, PointF(0, 0), &sf, &misura);
            ombreggiato(g, L"\u25CF", f, q, sf, colore(pallino));
            const std::wstring resto = t.substr(1);
            RectF q2(q.X + misura.Width - 2 * k, q.Y, q.Width, q.Height);
            ombreggiato(g, resto, f, q2, sf, colore(r[i].c));
        } else {
            ombreggiato(g, t, f, q, sf, colore(r[i].c));
        }
        yy += a;
    }
}

}  // namespace gdi
using namespace gdi;

Cartello disegna(const Dati &d) {
    if (d.w < 1 || d.h < 1) return {};
    Bitmap b(d.w, d.h, PixelFormat32bppPARGB);
    {
        Graphics g(&b);
        g.Clear(Color(0, 0, 0, 0));
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const float k = d.dpi / 96.f;
        const float mx = 14 * k, alto = 10 * k, basso = float(d.h) - 12 * k - float(d.bassoLibero);
        angolo(g, d.as, mx, alto, false, false, d.dpi, d.pallino);
        angolo(g, d.ad, float(d.w) - mx, alto, true, false, d.dpi, 0);
        angolo(g, d.bs, mx, basso, false, true, d.dpi, 0);
        angolo(g, d.bd, float(d.w) - mx, basso, true, true, d.dpi, 0);
        if (!d.perso.empty()) {
            Font f(famiglie().ui, 20 * k, FontStyleBold, UnitPixel);
            StringFormat sf(StringFormatFlagsNoWrap);
            sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
            sf.SetTrimming(StringTrimmingEllipsisCharacter);
            const RectF r(0, 36 * k, float(d.w), 48 * k);
            SolidBrush rosso(Color(255, 200, 24, 24)), bianco(Color(255, 255, 255, 255));
            g.FillRectangle(&rosso, r);
            g.DrawString(d.perso.c_str(), INT(d.perso.size()), &f, r, &sf, &bianco);
        } else if (!d.avviso.empty()) {              // come il Mac: fascia gialla, testo nero, in alto al centro
            Font f(famiglie().ui, 15 * k, FontStyleBold, UnitPixel);
            StringFormat sf(StringFormatFlagsNoWrap);
            sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
            sf.SetTrimming(StringTrimmingEllipsisCharacter);
            RectF m;
            g.MeasureString(d.avviso.c_str(), INT(d.avviso.size()), &f, PointF(0, 0), &m);
            const float w = std::min(m.Width + 24 * k, float(d.w) - 28 * k), h = 26 * k;
            RectF r((float(d.w) - w) / 2, 36 * k, w, h);
            SolidBrush accento(Color(255, STX_ACCENTO)), nero(Color(255, 0, 0, 0));
            g.FillRectangle(&accento, r);
            g.DrawString(d.avviso.c_str(), INT(d.avviso.size()), &f, r, &sf, &nero);
        }
    }
    return copia(b);
}

Barra disegnaBarra(const std::vector<Voce> &voci, int dpi) {
    Barra out;
    const float k = dpi / 96.f;
    Font nome(famiglie().ui, 13 * k, FontStyleBold, UnitPixel), tasto(famiglie().mono, 11 * k, FontStyleRegular, UnitPixel);
    Font segno(famiglie().simboli, 15 * k, FontStyleRegular, UnitPixel);      // ⚙ (GDI+ non lo cerca da solo in un altro font)
    auto fontDi = [&](const Voce &v) -> const Font & { return v.testo == L"\u2699" ? segno : nome; };
    StringFormat sf(StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    sf.SetLineAlignment(StringAlignmentCenter);
    // prima si misurano i pulsanti
    Bitmap prova(1, 1, PixelFormat32bppPARGB);
    Graphics gm(&prova);
    gm.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    const float spazio = 14 * k, bordo = 14 * k, tra = 6 * k, h = 34 * k;
    struct Misura { float n, t; };
    std::vector<Misura> mis;
    float largo = bordo;
    for (size_t i = 0; i < voci.size(); i++) {
        RectF a, b;
        gm.MeasureString(voci[i].testo.c_str(), INT(voci[i].testo.size()), &fontDi(voci[i]), PointF(0, 0), &sf, &a);
        if (!voci[i].tasto.empty()) gm.MeasureString(voci[i].tasto.c_str(), INT(voci[i].tasto.size()), &tasto, PointF(0, 0), &sf, &b);
        mis.push_back({ a.Width, voci[i].tasto.empty() ? 0 : b.Width + tra });
        if (i > 0) largo += voci[i].separa ? 2 * spazio + 1 : spazio;
        largo += a.Width + mis.back().t;
    }
    largo += bordo;
    const int W = int(largo + 0.99f), H = int(h + 0.5f);
    Bitmap b(W, H, PixelFormat32bppPARGB);
    {
        Graphics g(&b);
        g.Clear(Color(0, 0, 0, 0));
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        // fondo scuro semitrasparente con gli angoli tondi (sul Mac: vetro sfocato "hudWindow")
        GraphicsPath p;
        const float r = 10 * k, d = 2 * r;
        p.AddArc(0.f, 0.f, d, d, 180, 90); p.AddArc(W - d, 0.f, d, d, 270, 90);
        p.AddArc(W - d, H - d, d, d, 0, 90); p.AddArc(0.f, H - d, d, d, 90, 90);
        p.CloseFigure();
        SolidBrush fondo(Color(205, 30, 30, 32));
        g.FillPath(&fondo, &p);
        Pen orlo(Color(40, 255, 255, 255), 1);
        g.DrawPath(&orlo, &p);
        float x = bordo;
        for (size_t i = 0; i < voci.size(); i++) {
            const Voce &v = voci[i];
            if (i > 0) {
                if (v.separa) {
                    x += spazio;
                    SolidBrush l(Color(64, 255, 255, 255));
                    g.FillRectangle(&l, RectF(x, (H - 16 * k) / 2, 1, 16 * k));
                    x += 1 + spazio;
                } else x += spazio;
            }
            const BYTE a = v.abilitato ? 255 : 100;
            SolidBrush bn(colore(v.colore, a)), bt(Color(BYTE(a * 0.4f), 255, 255, 255));
            g.DrawString(v.testo.c_str(), INT(v.testo.size()), &fontDi(v), RectF(x, 0, mis[i].n + 4 * k, float(H)), &sf, &bn);
            if (!v.tasto.empty())
                g.DrawString(v.tasto.c_str(), INT(v.tasto.size()), &tasto, RectF(x + mis[i].n + tra, 1 * k, mis[i].t + 4 * k, float(H)), &sf, &bt);
            const float fine = x + mis[i].n + mis[i].t;
            out.zone.push_back({ v.id, RECT{ LONG(x - spazio / 2), 0, LONG(fine + spazio / 2), LONG(H) }, v.aiuto });
            x = fine;
        }
    }
    out.c = copia(b);
    return out;
}

}  // namespace osd
