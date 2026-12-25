// Vista "Regia" come mac/app/Regia.swift (dal 16 dic 2026, bozza in bozze-ui/regia.html): Raw e Output affiancati,
// striscia del replay (clic = slow-mo da quel punto), quattro tasti grandi, livello audio e riga di stato.
// Si alterna con l'OSD (tasto W) o si spegne dal pannello (Output › Window). Solo nella finestra: non va in uscita,
// OBS, registrazioni o diretta.
// Disegno: i due video li mette la scheda video nei riquadri (Schermo), sopra va una "velina" con fondo, titoli,
// tasti e stato (buchi trasparenti sui riquadri, thread del disegno); la striscia è un cartello a parte che prepara
// il thread della finestra, dove arrivano i clic.
#pragma once
#include <windows.h>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "osd.h"
#include "schermo.h"
struct AVFrame;

namespace regia {

constexpr double kMemoria = 60;                  // secondi del replay (Registratore::kMemoria)

/// Miniatura dell'uscita per la striscia (BGRA, 160 px di larghezza).
struct Miniatura { double t; int w, h; std::vector<uint32_t> px; };
using Miniature = std::vector<std::shared_ptr<const Miniatura>>;

/// Miniature dell'uscita, quattro al secondo (~5 MB per un minuto). aggiungi() dal thread del disegno.
class Archivio {
public:
    void aggiungi(const AVFrame *f, double t);   // NV12 o YUV 4:2:0
    Miniature elenco();
    void svuota();
private:
    std::mutex m_;
    std::deque<std::shared_ptr<const Miniatura>> d_;
    double ultima_ = -10;
};

/// Dove sta ogni pezzo, nell'area del video (w×h, pannello escluso).
struct Posti {
    RECT raw{}, out{};                           // riquadri dei due video
    RECT striscia{}, tasti[4]{}, audio{}, stato{};
    int titolo = 0;                              // y dei titoli sopra i riquadri
};
Posti disponi(int w, int h, int dpi);

/// Tasto grande: nome, tasto e una riga di stato sotto. luce: acceso del colore `acceso`.
struct Tasto {
    std::wstring nome, tasto, stato;
    COLORREF acceso = 0;
    bool luce = false, abilitato = true;
    bool operator==(const Tasto &o) const {
        return nome == o.nome && tasto == o.tasto && stato == o.stato && acceso == o.acceso && luce == o.luce && abilitato == o.abilitato;
    }
};
/// Suggerimento dei tasti grandi (0 REC, 1 REPLAY, 2 SLOW-MO, 3 LIVE) e del livello audio (4).
const wchar_t *aiutoTasto(int i);

struct Dati {
    int w = 0, h = 0, dpi = 96;
    std::vector<osd::Riga> rawAlto, rawBasso;    // OSD dentro il riquadro Raw
    COLORREF pallino = 0;
    std::wstring notaOut, tally;                 // tally: PROGRAM, ON AIR, REC, SLOW-MO
    COLORREF tallyFondo = 0, tallyTesto = 0, bordoOut = 0;
    BYTE tallyAlfa = 255;
    bool bordo = false;                          // bordo dell'Output colorato (bordoOut)
    Tasto tasti[4];
    int audio = 0;                               // 0…100
    std::wstring stato, avviso;
    bool operator==(const Dati &o) const {
        for (int i = 0; i < 4; i++) if (!(tasti[i] == o.tasti[i])) return false;
        return w == o.w && h == o.h && dpi == o.dpi && rawAlto == o.rawAlto && rawBasso == o.rawBasso && pallino == o.pallino &&
               notaOut == o.notaOut && tally == o.tally && tallyFondo == o.tallyFondo && tallyTesto == o.tallyTesto &&
               bordoOut == o.bordoOut && tallyAlfa == o.tallyAlfa && bordo == o.bordo && audio == o.audio && stato == o.stato &&
               avviso == o.avviso;
    }
};
/// Velina grande quanto l'area: tutto tranne i video (riquadri trasparenti).
Cartello disegna(const Dati &d, const Posti &p);

/// Striscia del replay (fino a 1 minuto) con le miniature dell'uscita, come una timeline (StrisciaReplay del Mac).
/// - Riquadro giallo = pezzo che va in slow-mo: clic o trascinamento = slow-mo da lì; il bordo sinistro si tira
///   per cambiare la durata (2–30 s).
/// - Segnalini bianchi: tasto B durante il dal vivo; si trascinano per correggerli, clic = slow-mo centrato,
///   clic destro = via.
/// - Zoom: rotellina sopra la barra, o i tasti 10/20/30/60 s accanto al titolo (anche la durata salvata con S).
/// - Rallentamento: 2× a 50/60 fps; a 100 fps tasti 2× / 4×.
/// - SAVE CLIP (Shift+S): salva solo il pezzo del riquadro giallo, a velocità normale.
/// Si usa solo dal thread della finestra; coordinate nella striscia.
class Striscia {
public:
    static constexpr double kZoom[4] = { 10, 20, 30, 60 };
    double durata = 0;                           // secondi nel replay
    bool attivo = false;                         // slow-mo in corso
    bool sceltaManuale = false;                  // riquadro spostato a mano: lo slow-mo parte da lì, col tasto (come il Mac)
    double scelto = 10, lungo = 10;              // secondi fa in cui inizia il pezzo giallo; sua durata
    double vista = 60;                           // secondi mostrati (zoom) = durata del replay salvato con S
    std::vector<double> fattori{ 2 };
    double fattore = 2;
    bool inMano() const { return presa_ != nulla; }
    void segna(double ora);                      // tasto B
    enum Esito { niente = 0, ridisegna = 1, slowmo = 2, clip = 4, zoom = 8, sceltoFattore = 16, sceltaDurata = 32 };
    int giu(int x, int y, double ora);
    int trascina(int x, int y, double ora);
    int su(int x, int y, double ora);
    int destro(int x, int y, double ora);
    int rotella(int scatti);
    bool maniglia(int x, int y) const;           // sul bordo del riquadro giallo (cursore ↔)
    bool tastino(int x, int y) const;            // su un tasto (zoom, 2×/4×, SAVE CLIP)
    const wchar_t *aiuto(int x, int y) const;
    Cartello disegna(int w, int h, int dpi, const Miniature &m, double ora);
private:
    enum Presa { nulla, sposta, bordo, segnale } presa_ = nulla;
    size_t segnoI_ = 0;
    int x0_ = 0;
    std::vector<double> segni_;                  // istanti (adesso())
    RECT barra_{};
    std::vector<std::pair<double, RECT>> zoomR_, fattR_;
    RECT clipR_{};
    int dpi_ = 96;
    double x(double fa) const;
    double fa(int x) const;
    double limita(double s) const;
    int segnoVicino(int x, double ora) const;
    int px(double v) const { return MulDiv(int(v * 100), dpi_, 9600); }
};

}  // namespace regia
