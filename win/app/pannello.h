// Pannello impostazioni come IM-LINK Mac: a destra, largo 280 punti, si apre e si chiude con Tab. Dal 24 dic 2026, come
// sul Mac (Fianco.swift), accanto c'è una colonna di icone sempre in vista (SISNET · Source · Record · Live · Phones ·
// Output):
// ogni icona apre solo la sua sezione, ripremendola il pannello si chiude. I comandi (Rec, Replay,
// Slow-mo, Live, Raw/Output) stanno nella barra sopra il video (main.cpp). Disegnato con GDI in un'immagine che il
// thread del disegno mette a schermo; i clic arrivano dalla finestra. Si usa solo dal thread della finestra.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "impostazioni.h"
#include "schermo.h"

class Pannello {
public:
    enum Azione { nulla = 0, cambiate = 1, rec = 2, replay = 4, intero = 8, ridisegna = 16, vai = 32, chiave = 64,
                  rallenty = 128, cartella = 4096, apriChiudi = 16384, telefoni = 32768, copia = 65536,
    };
    static int larghezza(int dpi) { return MulDiv(280, dpi, 96); }
    static int fianco(int dpi) { return MulDiv(62, dpi, 96); }      // colonna di icone (come Fianco.larghezza del Mac)
    static constexpr int kSchede = 7;
    static constexpr int kSisnet = 1;            // sezione SISNET (al posto di Image; Color, la 2, non c'è più)
    static constexpr int kTelefoni = 5;          // sezione Phones
    /// Il collegamento al video da incollare in un altro programma di questo PC.
    std::wstring link() const { return L"http://127.0.0.1:" + std::to_wstring(telPorta) + L"/video"; }
    bool videoArriva = false, copiato = false;   // stato da mostrare nella sezione SISNET
    static const wchar_t *const *nomiSchede();
    /// Suggerimento sotto il mouse (coordinate del pannello), nullptr se non c'è.
    const wchar_t *aiuto(int x, int y) const;
    Impostazioni imp;
    bool registrando = false;
    bool aperto = false;                         // pannello aperto (la colonna di icone c'è sempre)
    // condivisione ai telefoni (Phones): stato da mostrare, lo aggiorna la finestra
    bool telAcceso = false;
    int telQuanti = 0;
    int telPorta = 0;
    std::string telIndirizzo, telErrore;
    std::wstring telTempi;                       // misura e tempi di /video, vuoto se nessuno guarda
    int provaScorri = 0;                              // solo prove: scorrimento iniziale (px)
    bool rallentando = false;                    // per la scritta del pulsante
    int secondi = 0;
    std::vector<std::wstring> schermi;           // schermi esterni collegati (nomi), dalla finestra
    std::vector<std::pair<std::wstring, std::wstring>> microfoni;   // (identificativo, nome)
    bool inDiretta = false, inOnda = false;      // diretta avviata / trasmette davvero
    std::wstring statoDiretta = L"Off";
    float livello = 0;                           // audio della diretta, 0…1
    /// w comprende la colonna di icone; col pannello chiuso si disegna solo quella.
    Cartello disegna(int w, int h, int dpi);
    /// Mouse nelle coordinate del pannello. ruota: scatti della rotella (WM_MOUSEWHEEL). Ritorna Azione.
    int mouse(HWND f, UINT msg, int x, int y, int ruota = 0);
    void lasciaMouse() { preso_ = -1; }          // Windows ha tolto il mouse alla finestra (WM_CAPTURECHANGED)
    /// Mouse sopra la colonna di icone (coordinate del pannello; fuori = negative): true se va ridisegnata.
    bool passa(int x, int y);

private:
    enum Id {
        kRec, kSalva, kRaw, kOut, kIntero, kRegistra, kReplay, kStab, kIntensita, kFish, kCampo, kZoom, kFormato,
        kInquadra, kLum, kCon, kSat, kAzzera, kLut, kLutForza, kLogo, kAngolo, kLogoImg, kLogoDim, kObs, kHdmi,
        kHdmiSorgente, kVai, kSorgente,
        kServizio, kChiave, kQualita, kMic, kMicVol, kMusica, kMusicaVol,
        kRallenty, kLogoScegli, kFinestra, kCartella, kCondividi, kCondividiRete, kCentra, kCopia,
    };
    enum Tipo { pulsante, casella, tendina, cursore, testo };   // testo: solo per il suggerimento
    struct Zona { Id id; Tipo tipo; RECT r; bool attivo; const wchar_t *aiuto; };
    bool attivo(Id id) const;
    double valore(Id id, double &min, double &max) const;
    void metti(Id id, double v);
    std::vector<std::wstring> voci(Id id) const;
    int scelta(Id id) const;
    int scegli(HWND f, Id id, int k);            // ritorna Azione
    void cursoreA(const Zona &z, int x);
    std::wstring scegliFile(HWND f, int tipo);   // 0 LUT, 1 immagine, 2 audio

    std::vector<Zona> zone_;
    int scorri_ = 0, alto_ = 0, h_ = 0, dpi_ = 96, altoSchede_ = 0, wContenuto_ = 0;
    RECT schede_[kSchede] = {};
    int preso_ = -1;                             // cursore che si sta trascinando
    int sopra_ = -1;                             // icona della colonna sotto il mouse
};
