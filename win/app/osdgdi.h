// Pezzi di GDI+ in comune fra OSD, barra comandi e vista Regia (osd.cpp, regia.cpp).
#pragma once
#include <windows.h>
#include <algorithm>
#include <string>
#include <vector>
namespace Gdiplus { using std::min; using std::max; }
#include <objidl.h>
#include <gdiplus.h>
#include "osd.h"

namespace osd {
namespace gdi {
struct Famiglie {
    Famiglie();
    Gdiplus::FontFamily *mono, *ui, *simboli;    // Consolas, Segoe UI, Segoe UI Symbol (o di riserva, per esempio in Wine)
};
const Famiglie &famiglie();                     // una per thread: GDI+ si usa da due thread (disegno e finestra)
Gdiplus::Color colore(COLORREF c, BYTE a = 255);
Cartello copia(Gdiplus::Bitmap &b);             // BGRA premoltiplicato
/// Testo con ombra nera, come l'OSD.
void ombreggiato(Gdiplus::Graphics &g, const std::wstring &t, const Gdiplus::Font &f, Gdiplus::RectF r,
                 const Gdiplus::StringFormat &sf, Gdiplus::Color c);
/// Righe dell'OSD in un angolo (la prima più grande). destra: allineate a destra; basso: l'ultima finisce a y.
void angolo(Gdiplus::Graphics &g, const std::vector<Riga> &r, float x, float y, bool destra, bool basso, int dpi, COLORREF pallino);
}  // namespace gdi
}  // namespace osd
