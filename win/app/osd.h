// Finestra "OSD" come IM-LINK Mac dal 16 dic 2026 (bozze-ui/SPEC.md): dati negli angoli sopra il video, come
// l'OSD dei goggles, e barra comandi piccola in basso al centro. Solo nella finestra: non vanno mai nell'uscita,
// nelle registrazioni, in OBS o nella diretta. Disegnati con GDI+ in "veline" trasparenti (BGRA premoltiplicato).
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "schermo.h"

namespace osd {

struct Riga {
    std::wstring t;
    COLORREF c;
    bool operator==(const Riga &o) const { return t == o.t && c == o.c; }
};

struct Dati {
    std::vector<Riga> as, ad, bs, bd;   // alto sinistra, alto destra, basso sinistra, basso destra
    COLORREF pallino = 0;               // colore del primo carattere di as[0] (il pallino dello stato)
    std::wstring avviso;                // messaggio del momento (giallo, in alto al centro)
    std::wstring perso;                 // "VIDEO LOST": fascia rossa grande, finché il video non torna
    int w = 0, h = 0, dpi = 96;
    int bassoLibero = 0;                // px liberi in basso (sopra la barra comandi quando si vede)
    bool operator==(const Dati &o) const {
        return as == o.as && ad == o.ad && bs == o.bs && bd == o.bd && pallino == o.pallino && avviso == o.avviso && perso == o.perso &&
               w == o.w && h == o.h && dpi == o.dpi && bassoLibero == o.bassoLibero;
    }
};

/// Velina grande quanto l'area del video (w×h).
Cartello disegna(const Dati &d);

/// Pulsante della barra comandi: nome e, accanto in grigio, il suo tasto. separa: linea verticale prima.
struct Voce {
    int id;
    std::wstring testo, tasto, aiuto;
    COLORREF colore = RGB(255, 255, 255);
    bool abilitato = true, separa = false;
    bool operator==(const Voce &o) const {
        return id == o.id && testo == o.testo && tasto == o.tasto && colore == o.colore && abilitato == o.abilitato && separa == o.separa;
    }
};

struct Barra {
    Cartello c;
    struct Zona { int id; RECT r; std::wstring aiuto; };
    std::vector<Zona> zone;             // nelle coordinate della barra
};

/// Barra comandi (si usa dal thread della finestra).
Barra disegnaBarra(const std::vector<Voce> &voci, int dpi);

}  // namespace osd
