// IM-LINK Win — finestra, pannello, stato del collegamento, schermo intero.
// Tasti (come il Mac): F, F11 o doppio clic schermo intero; Tab (o D) pannello; O dati negli angoli; W OSD / Regia;
// U video grezzo / uscita; R registra; S salva il replay, Shift+S la clip del riquadro giallo; M slow-mo; B segnalino;
// L diretta; Esc esce dallo schermo intero.
// Prove: "IM-LINK Win.exe" --goggles 127.0.0.1:9003 [--prova SECONDI FILE]  (scrive FILE e FILE.bmp)
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <timeapi.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "attesa.h"
#include "avvisi.h"
#include "chiavi.h"
#include "decoder.h"
#include "diretta.h"
#include "impostazioni.h"
#include "osd.h"
#include "pannello.h"
#include "regia.h"
#include "registratore.h"
#include "regfinestra.h"
#include "regnativo.h"
#include "ricevitore.h"
#include "rivedi.h"
#include "schermo.h"
#include "spout.h"
#include "telefoni.h"
#include "tempo.h"
#include "versione.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/frame.h>
}

namespace {

constexpr wchar_t kTitolo[] = L"IM-LINK Win " IML_VERSIONE_W;
constexpr COLORREF kGiallo = RGB(0xfe, 0xd4, 0x01), kVerde = RGB(0x32, 0xd7, 0x4b), kRosso = RGB(0xff, 0x45, 0x3a),
                   kArancio = RGB(0xff, 0x9f, 0x0a), kBianco = RGB(255, 255, 255);
constexpr UINT kErrore = WM_APP + 1, kFineProva = WM_APP + 2, kImpostaCavo = WM_APP + 3, kEsternoLibero = WM_APP + 4,
               kDirettaFallita = WM_APP + 5;
constexpr UINT_PTR kOrologio = 1, kSuggerimento = 2, kStriscia = 3, kRiparti = 4, kManca = 5;

// --- dati scambiati fra i thread

HWND g_finestra;
HANDLE g_sveglia;                        // c'è qualcosa da ridisegnare
std::atomic<int> g_w{ 0 }, g_h{ 0 }, g_dpi{ 96 };
std::atomic<bool> g_barra{ false }, g_intero{ false }, g_fine{ false };   // g_barra: pannello a schede aperto (Tab o D)
// barra comandi sopra il video (come il Mac): si vede fino a quest'ora, poi sfuma (3 s senza muovere il mouse)
std::atomic<double> g_comandiFino{ 0 };
/// Alto della barra comandi: con il video stretto (pannello aperto) sale sopra le righe dell'OSD in basso.
int altoBarra(int aw, int bw, int bh, int h, int dpi) {
    const bool stretto = aw < bw + 2 * MulDiv(175, dpi, 96);
    return h - MulDiv(14, dpi, 96) - bh - (stretto ? MulDiv(40, dpi, 96) : 0);
}
bool g_provaCondividi = false;           // solo prove: --condividi
bool g_provaFormati = false;             // solo prove: --prova-formati (cambia formato ogni 0,7 s, per il crash del 25 dic)
constexpr UINT_PTR kProvaFormati = 7;
int g_provaLuce = -1;                    // solo prove: --prova-luce 1/2/3 (rosso, giallo, verde)
std::wstring g_provaModello;             // solo prove: --prova-modello "Goggles 3"
bool g_provaPannello = false;            // solo prove: pannello aperto all'avvio (--pannello)
bool g_provaRegia = false;               // solo prove: vista Regia all'avvio (--regia)
std::atomic<uint64_t> g_decodificate{ 0 };
// Indirizzo del cavo: 0 = da chiedere, 1 = Windows sta chiedendo il permesso, 2 = rifiutato o non riuscito (tasto C)
std::atomic<int> g_permesso{ 0 };
Registratore g_regU("volo", true);       // uscita elaborata, con il replay
Registratore g_regO("originale", false); // originale dei goggles (se scelto in "R records")
RegFinestra g_regF;                     // "Whole window (with panel)"
Rallenty g_rallenty;                     // tasto M: ultimi secondi al rallentatore
std::mutex g_mRivedi;                    // ultima immagine rivista (ultimi secondi), non ancora a schermo
AVFrame *g_rivedi = nullptr;
bool rivediAttivo() { return g_rallenty.attivo(); }
void consegnaRivedi(const AVFrame *f) {
    {
        std::lock_guard<std::mutex> l(g_mRivedi);
        av_frame_unref(g_rivedi);
        if (av_frame_ref(g_rivedi, f) < 0) return;
    }
    SetEvent(g_sveglia);
}
RegNativo g_regN;                        // IM-TAP: originale copiato senza ricompressione
std::atomic<double> g_nascondiFino{ 0 }; // ricollegamento chiesto: lo schermo resta sull'ultima immagine buona
std::atomic<double> g_tapAspettaIrap{ 0 }; // IM-TAP: fino a quest'ora (o al primo IRAP) le immagini non si mostrano
Ricevitore *g_rx = nullptr;
bool g_tapProva = false;                 // solo prove: --imtap HOST:PORTA
std::string g_tapIndirizzo;
Diretta g_diretta;                       // diretta RTMP (uscita + audio)
ImpAudio audioDa(const Impostazioni &i) { return ImpAudio{ i.mic, i.micVol, i.musica, i.musicaVol }; }



std::mutex g_mImp;                       // impostazioni: le cambia il pannello, le usa il disegno
Impostazioni g_imp;
std::atomic<int> g_impVer{ 0 };
std::mutex g_mPan;                       // immagine del pannello pronta per lo schermo
Cartello g_cartPan;
/// Larghezza a destra del video: colonna di icone (sempre, come il Mac) + pannello se aperto. A schermo intero col
/// pannello chiuso sparisce anche la colonna (come segnaFianco() del Mac).
int larghezzaLato(int w, int dpi) {
    if (g_intero && !g_barra) return 0;
    return std::max(0, std::min(w, (g_barra ? Pannello::larghezza(dpi) : 0) + Pannello::fianco(dpi)));
}
bool g_panNuovo = false;
Cartello g_cartBarra;                    // barra comandi pronta per lo schermo (anche lei sotto g_mPan)
bool g_barraNuova = false;
Cartello g_cartStriscia;                 // striscia del replay della Regia, pronta per lo schermo (sotto g_mPan)
bool g_strisciaNuova = false;
regia::Archivio g_miniature;             // miniature dell'uscita per la striscia del replay
std::atomic<bool> g_regiaSu{ false };    // la Regia è a schermo (la decide il disegno: vista Regia e video)
/// Vista Regia voluta (come il Mac): Output › Window e tasto W.
bool vuoleRegia(const Impostazioni &i) { return i.finestra == 2 || (i.finestra == 0 && i.regia); }

std::atomic<HWND> g_esterno{ nullptr };  // finestra sul secondo schermo voluta (la crea la finestra, la usa il disegno)

std::mutex g_mImmagine;                  // ultima immagine decodificata, non ancora a schermo
AVFrame *g_immagine = nullptr;
double g_arrivo = 0;

double g_prova = 0;                      // solo prove: durata in secondi
bool g_provaApertura = false;            // solo prove: apertura anche con --prova
bool g_hdmiProva = false;                // solo prove: lo schermo principale conta come "secondo schermo"
std::wstring g_provaFile;

// --- scritte (GDI): si rifanno solo quando cambiano

struct Scritte {
    Stato stato = Stato::senzaRete;
    Cavo cavo = Cavo::nessuno;
    int permesso = 0;
    bool rec = false;
    std::wstring testo, avviso;
    bool persiTanti = false;
    int w = 0, h = 0, dpi = 96;
    std::wstring tap;                    // IM-TAP: indirizzo provato; vuoto = liveview DJI
    std::wstring nota;                   // spiegazione in più dal ricevitore
    bool n3 = false;                     // Goggles N3 sul cavo (non hanno la liveview DJI)
    bool pronto = false;                 // "pronti: accendi la O4" che regge da almeno 4 s (FiltroStato)
    bool riaggancio = false;             // il video c'era e il collegamento è caduto: la O4 è accesa, magari in volo
    int luce = 0;                        // semaforo: 0 spento, 1 rosso, 2 giallo, 3 verde (vedi luceAttesa)
    std::wstring luceTesto;
    std::wstring modello;                // goggles sul cavo, sotto il disegno
    bool g3Cavo = false;                 // Goggles 3 sul cavo (non N3)
    bool operator==(const Scritte &o) const {
        return luce == o.luce && luceTesto == o.luceTesto && modello == o.modello && g3Cavo == o.g3Cavo && pronto == o.pronto && riaggancio == o.riaggancio && tap == o.tap && nota == o.nota && stato == o.stato && rec == o.rec && avviso == o.avviso && cavo == o.cavo && permesso == o.permesso && n3 == o.n3 && testo == o.testo && persiTanti == o.persiTanti && w == o.w && h == o.h && dpi == o.dpi;
    }
};

/// Come FiltroLuce del Mac (24 dic 2026). I G3 all'avvio spariscono dall'USB due volte (~1,4 s e ~0,7 s) e un riattacco del
/// cavo in volo dura poco: il rosso ("nessun collegamento") compare solo dopo 5 s di assenza; "pronti: accendi la O4"
/// solo se regge da 4 s e, una volta mostrato, non cade per un attimo. Se il video c'era e il collegamento cade, per 20 s
/// dopo il ritorno (o finché manca, fino a 60 s) non si dice mai di spegnere o accendere la O4.
struct FiltroStato {
    static constexpr double perStaccati = 5, perPronti = 4, perCadere = 4, perRipresa = 20, perDimenticare = 60;
    double collegatiAl = -1e9, videoAl = -1e9, tornatoDal = -1, prontoDal = -1, maleDal = -1;
    bool caduto = false, prontoMostrato = false;
    struct Esito { Stato stato; bool pronto, riaggancio; };
    Esito passo(Stato vero, bool immagini, bool prontoGrezzo, double ora) {
        if (vero != Stato::senzaRete) collegatiAl = ora;
        if (vero == Stato::video && immagini) { videoAl = ora; caduto = false; tornatoDal = -1; }
        else if (videoAl > -1e8) {
            if (vero == Stato::senzaRete || !caduto) { caduto = true; tornatoDal = -1; }
            if (vero == Stato::senzaRete && ora - videoAl > perDimenticare) { videoAl = -1e9; caduto = false; }
            else if (vero != Stato::senzaRete) {
                if (tornatoDal < 0) tornatoDal = ora;
                if (ora - tornatoDal >= perRipresa) { videoAl = -1e9; caduto = false; }   // poi è un avvio normale
            }
        }
        Esito e{ vero, false, caduto };
        if (vero == Stato::senzaRete && ora - collegatiAl < perStaccati) e.stato = Stato::attesa;
        // verde ("accendi la O4") solo se regge da 4 s; una volta acceso non cade per meno di 4 s
        if (prontoGrezzo) { maleDal = -1; if (prontoDal < 0) prontoDal = ora; if (ora - prontoDal >= perPronti) prontoMostrato = true; }
        else {
            prontoDal = -1;
            if (prontoMostrato) { if (maleDal < 0) maleDal = ora; if (ora - maleDal >= perCadere || vero == Stato::video) prontoMostrato = false; }
        }
        e.pronto = prontoMostrato && e.stato != Stato::senzaRete && e.stato != Stato::video;
        return e;
    }
};

// Semaforo della schermata d'attesa, come Semaforo.swift del Mac (24 dic 2026): dice quando accendere la O4.
const wchar_t *const kAccendi = L"Ready. Turn on the O4", *const kAspetta = L"Getting ready. Keep the O4 off",
                     *const kRiaccendi = L"Turn the O4 off and on", *const kRiprende = L"Reconnecting. Leave the O4 on",
                     *const kStaccati = L"Goggles not connected", *const kControlla = L"Check the goggles";

/// Nome dei goggles sul cavo da mostrare sotto il disegno (SorgenteAuto.swift del Mac). Vuoto = niente sul cavo.
std::wstring nomeGoggles(int g) {
    if ((g & kAltri) && (g & (kG3 | kN3))) return L"2 goggles connected";
    if (g & kAltri) return L"Goggles Integra";
    return g & kN3 ? L"Goggles N3" : g & kG3 ? L"Goggles 3" : g ? L"DJI goggles" : L"";
}

/// La luce, già filtrata da FiltroStato: il rosso solo dopo 5 s senza goggles sul cavo, il verde solo se regge da 4 s,
/// e se il video c'era e il collegamento è caduto mai "spegni" o "accendi" (giallo "Reconnecting").
/// `staccati`: nessun goggles sul cavo da almeno 5 s.
std::pair<int, const wchar_t *> luceAttesa(const Statistiche &s, const FiltroStato::Esito &e, bool staccati, bool n3) {
    if (e.stato == Stato::video) return { 0, L"" };
    if (s.imtapDove.rfind("INTEGRA", 0) == 0) {
        if (s.imtapDove == "INTEGRA off") return { 0, L"" };
        if (e.riaggancio) return { 2, kRiprende };
        if (!staccati && s.nota.find("started mid-stream") != std::string::npos) return { 2, kRiaccendi };
        if (s.stato == Stato::attesa) return e.pronto ? std::make_pair(3, kAccendi) : std::make_pair(2, kAspetta);
        if (staccati) return { 1, kStaccati };
        // appena attaccati adb non risponde ancora: non è un guasto
        const bool ok = s.nota.empty() || s.nota.find("don't answer") != std::string::npos || s.nota.find("disconnected") != std::string::npos;
        return ok ? std::make_pair(2, kAspetta) : std::make_pair(1, kControlla);
    }
    if (e.riaggancio) return { 2, kRiprende };
    if (n3) return { 1, kControlla };                 // N3 senza IM-TAP: niente liveview DJI, lo spiega il testo sotto
    if (e.pronto) return { 3, kAccendi };
    if (e.stato == Stato::senzaRete && staccati) return { 1, kStaccati };
    return { 2, kAspetta };
}

/// Titolo e spiegazione della schermata d'attesa secondo lo stato del collegamento.
attesa::Testi testiAttesa(const Scritte &s) {
    attesa::Testi x;
    x.colore = kGiallo;
    if (s.tap.rfind(L"INTEGRA", 0) == 0) {
        x.colore = s.stato == Stato::senzaRete ? kRosso : kGiallo;
        x.titolo = s.stato == Stato::senzaRete ? L"Waiting for the Integra video" : L"Integra connected: waiting for video\u2026";
        x.aiuto = L"Plug the Integra (with IM-TAP) into the PC with the USB-C cable with the O4 OFF, and turn the O4 on last, when IM-LINK says it is ready. IM-LINK reads the fast USB "
                  L"video, or turns on the goggles\u2019 video dump and reads it through adb (needs adb.exe). "
                  L"To go back to the normal DJI video choose Video source \u203A G3 \u00B7 DJI liveview in the panel.";
        if (s.nota == L"MISSING adb") {
            x.titolo = L"One thing is missing: adb";
            x.aiuto = L"Press \u201CInstall adb\u201D on the right (Tab key if you closed the panel): IM-LINK downloads it from Google and sets it up.\n\n"
                      L"Nothing to unzip, nothing to copy. You do it only once.";
        } else if (s.stato == Stato::senzaRete && s.nota.find(L"don't answer") != std::wstring::npos) {
            x.titolo = L"Connect the Integra";
            x.aiuto = L"Turn the goggles on, with the O4 off, and plug their USB-C cable into this PC. IM-LINK finds them by itself.\n\n"
                      L"Already plugged in? Unplug and replug the cable, or restart the goggles.";
        } else if (s.nota.find(L"two goggles") != std::wstring::npos) {
            x.titolo = L"Two goggles are connected";
            x.aiuto = L"Unplug the ones you are not using. IM-LINK sends nothing to the goggles until only the Integra is on the cable.";
        } else if (s.nota.find(L"not an Integra") != std::wstring::npos) {
            x.titolo = L"These are not the Integra";
            x.aiuto = L"For the G3 or N3 choose Video source \u203A G3 / N3 \u00B7 IM-TAP. For the Integra, unplug these and plug in the Integra. IM-LINK has sent nothing to these goggles.";
        } else if (!s.nota.empty()) x.aiuto += L"\n\n" + s.nota;
        // come sul Mac: cosa fare adesso, nel titolo. L'O4 va accesa per ultima.
        if (s.riaggancio && s.tap != L"INTEGRA off") {
            // Il video c'era e il cavo è caduto o appena tornato: la O4 è accesa e magari in volo. Né spegnerla né
            // accenderla (Mac, 24 dic 2026): con IM-TAP 0.1.40 o successiva il video riparte da solo.
            x.colore = kGiallo;
            x.titolo = L"Reconnecting: leave the O4 on";
            x.aiuto = L"The video was running and the goggles\u2019 connection dropped for a moment. IM-LINK picks it up again by itself: "
                      L"keep the cable plugged in. Nothing to do on the drone.";
        } else if (s.tap == L"INTEGRA off") {
            const bool ok = s.nota == L"SAFE";
            x.colore = kGiallo;
            x.titolo = ok ? L"You can unplug the goggles now" : L"Disconnecting the goggles\u2026";
            x.aiuto = ok ? L"The Integra is back to normal. To use it here again, press Connect goggles at the top, next to Source."
                         : L"Keep the cable plugged in.\n\n" + s.nota;
        } else if (s.stato == Stato::attesa && s.pronto) {
            x.titolo = L"Ready: turn on the O4";
            x.aiuto = L"If the O4 is already on, turn it off, wait 5 seconds and turn it on again.";
        } else if (s.stato == Stato::attesa) {
            x.titolo = L"Getting the Integra ready\u2026";
            x.aiuto = L"Keep the O4 off for now: it takes about 20 seconds.";
            if (!s.nota.empty()) x.aiuto += L"\n\n" + s.nota;
        }
    } else
    if (s.tap.empty() && s.n3 && s.stato != Stato::video) {
        // Gli N3 non hanno la liveview DJI: niente Share Liveview, e sul cavo la porta 9003 non risponde (sessione N3, 22 dic 2026)
        x.colore = kRosso;
        x.titolo = L"Goggles N3 have no DJI liveview: use IM-TAP";
        x.aiuto = L"The Goggles N3 don\u2019t have Share Liveview, and their USB-C cable gives no DJI video. With IM-TAP installed on the N3, "
                  L"choose Video source \u203A G3 / N3 \u00B7 IM-TAP in the panel and keep the address Auto.";
    } else if (!s.tap.empty() && s.stato == Stato::senzaRete) {
        x.colore = kRosso;
        x.titolo = L"Waiting for the IM-TAP stream";
        x.aiuto = L"IM-TAP must be running on the goggles. Address “Auto” tries the USB-C cable (192.168.60.2:5901), "
                  L"the goggles’ Wi-Fi (192.168.2.1:5901) and adb (127.0.0.1:5901: needs adb.exe, the app runs adb forward by itself). "
                  L"To go back to the normal DJI video choose Video source › DJI liveview in the panel.\n\nNo stream on " + s.tap;
    } else if (!s.tap.empty() && s.stato == Stato::attesa) {
        x.titolo = L"IM-TAP connected: waiting for video…";
        x.aiuto = L"The goggles’ IM-TAP answered. The picture starts with the next key frame.";
    } else if (s.cavo == Cavo::senzaIndirizzo) {
        x.titolo = L"USB cable found: setting it up";
        x.aiuto = s.permesso == 2
            ? L"The PC needs the address 192.168.60.1 on the goggles’ cable connection, and Windows must allow it. "
              L"Press C to try again (Windows asks for permission: choose Yes). It is needed only once."
            : L"The PC needs the address 192.168.60.1 on the goggles’ cable connection. Windows asks for permission "
              L"(only the first time): choose Yes.";
    } else if (s.stato == Stato::senzaRete) {
        x.colore = kBianco;
        x.titolo = L"Connect the goggles: Wi‑Fi or USB‑C cable";
        x.aiuto = L"Turn on Share Liveview to Mobile Device via Wi‑Fi on the goggles, then choose the "
                  L"DJI‑GOGGLES3‑… network from the Windows Wi‑Fi menu. Or plug in a USB‑C data cable and turn on "
                  L"Settings › About › OTG Wired Connection to Computer. The video starts by itself.";
    } else if (s.stato == Stato::attesa) {
        x.titolo = L"Waiting for video from the goggles…";
        x.aiuto = L"Make sure the drone is on and DJI Fly is closed on your phone. If Windows Firewall asks, choose Allow.";
    } else {
        x.titolo = L"The goggles answer but send no video";
        x.aiuto = L"Turn Share Liveview off and on again on the goggles, then reconnect the Wi‑Fi.";
    }
    // Come il Mac: il testo segue la luce filtrata, niente "Plug in the goggles" mentre si stanno solo ricollegando.
    // Restano i casi solo di Windows (permesso per l'indirizzo del cavo) e gli N3 senza IM-TAP.
    const bool integraQui = s.tap.rfind(L"INTEGRA", 0) == 0;
    if (s.luce && s.cavo != Cavo::senzaIndirizzo && !s.n3) {
        if (s.luceTesto == kRiprende) {
            x.colore = kGiallo;
            x.titolo = L"Reconnecting to the goggles…";
            x.aiuto = L"The video comes back by itself in a few seconds.";
        } else if (s.luceTesto == kAspetta && !integraQui) {
            x.colore = kGiallo;
            x.titolo = L"Getting the goggles ready…";
            x.aiuto = L"The light turns green when it’s time to turn on the O4.";
            if (s.g3Cavo && s.tap.empty())
                x.aiuto += L" On stock Goggles 3 turn on Settings › About › OTG Wired Connection to Computer and Share Liveview.";
        } else if (s.luceTesto == kAccendi && !integraQui) {
            x.colore = kGiallo;
            x.titolo = L"Waiting for video";
            x.aiuto = L"The video starts by itself a few seconds after the O4 links.";
            if (s.tap.empty())               // DJI liveview (non IM-TAP): senza Share Liveview il video non arriva mai (Mac, 25 dic 2026)
                x.aiuto += L" On stock Goggles 3 make sure Share Liveview is on (and OTG Wired Connection to Computer, if you use the USB-C cable).";
        }
    }
    x.colore = kBianco;                  // come il Mac: titolo sempre bianco, il colore lo dicono il semaforo e l'OSD
    x.luce = s.luce;
    x.luceTesto = s.luceTesto;
    x.modello = s.modello;
    x.avviso = s.avviso;
    x.tasti = L"IMFPV  ·  Tab settings  ·  F full screen  ·  U raw / output  ·  R record  ·  S save replay  ·  M slow-mo  ·  L live";
    return x;
}

// --- prove

void salvaBmp(const std::wstring &nome, const Cartello &c) {
    FILE *f = _wfopen(nome.c_str(), L"wb");
    if (!f) return;
    const DWORD n = DWORD(c.px.size() * 4);
    BITMAPFILEHEADER a = { 0x4d42, DWORD(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)) + n, 0, 0,
                           sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) };
    BITMAPINFOHEADER b = { sizeof b, c.w, -c.h, 1, 32, BI_RGB, n, 0, 0, 0, 0 };
    fwrite(&a, sizeof a, 1, f); fwrite(&b, sizeof b, 1, f); fwrite(c.px.data(), 4, c.px.size(), f);
    fclose(f);
}

struct Misure { std::vector<double> schermo, decodifica; std::mutex m; } g_misure;

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, size_t(q * double(v.size())))];
}

void scriviProva(const Statistiche &s, uint64_t disegnate, double durata, int vw, int vh) {
    FILE *f = _wfopen(g_provaFile.c_str(), L"w");
    if (!f) return;
    std::lock_guard<std::mutex> l(g_misure.m);
    const auto &r = g_misure.schermo, &d = g_misure.decodifica;
    fprintf(f, "stato %d, video %dx%d, durata %.1f s\n", int(s.stato), vw, vh, durata);
    fprintf(f, "pacchetti %llu, persi %llu, salti %llu, %.1f MB\n", (unsigned long long)s.ricevuti,
            (unsigned long long)s.persi, (unsigned long long)s.salti, double(s.byte) / 1e6);
    fprintf(f, "immagini decodificate %llu, a schermo %llu\n", (unsigned long long)g_decodificate.load(), (unsigned long long)disegnate);
    fprintf(f, "ritardo pacchetto-schermo ms: mediana %.1f  95%% %.1f  max %.1f\n", quantile(r, .5) * 1e3, quantile(r, .95) * 1e3, quantile(r, 1) * 1e3);
    fprintf(f, "tempo di decodifica per immagine ms: mediana %.1f  95%% %.1f\n", quantile(d, .5) * 1e3, quantile(d, .95) * 1e3);
    fclose(f);
}

// --- thread del disegno

// Ogni immagine d'uscita (thread del disegno). Mentre si rivedono gli ultimi secondi la diretta riceve le loro
// immagini; la registrazione dell'uscita, se è accesa, le riceve al ritmo del dal vivo (così il file non cambia
// velocità), altrimenti il replay continua a riempirsi dal vivo.
AVFrame *g_rivUltima = nullptr;          // ultima immagine rivista (thread del disegno)
Telefoni g_tel;                          // condivisione ai telefoni (Phones), come il Mac
constexpr UINT kTelefoniCambiati = WM_APP + 11;
void prodotta(AVFrame *o, double t) {
    if (!rivediAttivo()) g_tel.aggiungi(o);          // telefoni: il dal vivo; durante il replay le immagini rivedute (sotto)
    g_miniature.aggiungi(o, t);                      // per la striscia del replay (Regia), anche durante lo slow-mo
    if (rivediAttivo()) {
        if (!g_regU.vuoleRegistrare()) g_regU.immagine(o, t);
        else if (g_rivUltima && g_rivUltima->buf[0]) g_regU.immagine(g_rivUltima, t);
        return;
    }
    g_regU.immagine(o, t);
    g_diretta.aggiungi(o);
}

void disegno(Ricevitore *rx) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    g_rivUltima = av_frame_alloc();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);       // WIC, per il logo
    Schermo schermo;
    HRESULT hr = schermo.apri(g_finestra);
    if (FAILED(hr)) { PostMessageW(g_finestra, kErrore, WPARAM(hr), 0); return; }
    schermo.uscita().prodotta = prodotta;
    Spout spout;
    spout.apri(schermo.dispositivo());
    HWND esterno = nullptr;                              // finestra del secondo schermo in uso

    AVFrame *f = av_frame_alloc();
    osd::Dati fattoO;
    regia::Dati fattoR;
    int barraW = 0, barraH = 0;
    double mbit = 0, fps = 0, perc = 0;
    const double via = adesso();
    double primaConto = via, ritardo = 0;
    uint64_t primaByte = 0, primaImm = 0, disegnate = 0, salti = 0;
    Stato stato = Stato::senzaRete;
    FiltroStato filtro;
    FiltroStato::Esito esito{ Stato::senzaRete, false, false };
    double cavoVisto = -1e9, modelloVisto = -1e9;    // goggles visti sul cavo (semaforo e nome sotto il disegno)
    std::wstring modello;
    int luce = 0;
    const wchar_t *luceTesto = L"";
    int vw = 0, vh = 0, ver = -1;
    Impostazioni imp;

    // apertura all'avvio (non nelle prove, salvo --prova-apertura, né con le animazioni di Windows spente)
    BOOL animazioni = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animazioni, 0);
    double aperturaDa = (g_prova == 0 || g_provaApertura) && animazioni ? adesso() : -1, scenaDa = -1;
    DWORD attendi = 100;
    while (!g_fine) {
        WaitForSingleObject(g_sveglia, attendi);
        attendi = 100;
        if (g_fine) break;
        if (g_impVer != ver) {
            std::lock_guard<std::mutex> l(g_mImp);
            ver = g_impVer;
            imp = g_imp;
            schermo.uscita().imposta(imp);
        }
        {
            std::lock_guard<std::mutex> l(g_mPan);
            if (g_panNuovo) { schermo.caricaCartello(2, g_cartPan); g_panNuovo = false; }
        }
        const Statistiche s = rx->statistiche();
        if (s.salti != salti) { salti = s.salti; schermo.uscita().azzera(); g_miniature.svuota();
        }   // nuova sessione: si riparte da capo
        double ora = adesso();
        const double dt = ora - primaConto;
        if (dt >= 0.5) {
            const uint64_t im = g_decodificate;
            const uint64_t tot = s.persi + s.ricevuti;
            perc = tot ? double(s.persi) * 100 / double(tot) : 0;
            mbit = double(s.byte - primaByte) * 8 / dt / 1e6;
            fps = double(im - primaImm) / dt;
            primaConto = ora; primaByte = s.byte; primaImm = im;
        }
        // Schermo acceso e PC sveglio solo mentre arriva il video.
        if ((s.stato == Stato::video) != (stato == Stato::video))
            SetThreadExecutionState(ES_CONTINUOUS | (s.stato == Stato::video ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : 0));
        const bool integraQui = s.imtapDove.rfind("INTEGRA", 0) == 0;
        const bool prontoGrezzo = integraQui ? s.stato == Stato::attesa && s.nota.find(" ready. ") != std::string::npos
                                             : s.pronto && s.stato != Stato::senzaRete && s.stato != Stato::video;
        esito = filtro.passo(s.stato, fps > 0.5, prontoGrezzo, ora);
        stato = esito.stato;
        {
            const int gc = gogglesSulCavo();
            if (gc) cavoVisto = ora;
            const std::wstring m = nomeGoggles(gc);
            if (!m.empty()) { modello = m; modelloVisto = ora; }
            else if (ora - modelloVisto >= FiltroStato::perStaccati) modello.clear();   // resta mentre i goggles spariscono per un attimo
            const bool n3 = !s.imtap && (gc & kN3);
            std::tie(luce, luceTesto) = luceAttesa(s, esito, ora - cavoVisto >= FiltroStato::perStaccati, n3);
            if (g_provaLuce >= 1 && g_provaLuce <= 3) {
                luce = g_provaLuce;
                luceTesto = luce == 1 ? kStaccati : luce == 2 ? kAspetta : kAccendi;
            }
            if (!g_provaModello.empty()) modello = g_provaModello;
        }
        // Cavo senza indirizzo: Windows chiede il permesso una volta sola (se si rifiuta, tasto C).
        int zero = 0;
        if (s.cavo == Cavo::senzaIndirizzo && g_permesso.compare_exchange_strong(zero, 1))
            PostMessageW(g_finestra, kImpostaCavo, WPARAM(s.cavoIndice), 0);

        bool nuova = false;
        double arrivo = 0;
        {
            std::lock_guard<std::mutex> l(g_mImmagine);
            if (g_immagine->buf[0]) {
                av_frame_unref(f);
                av_frame_move_ref(f, g_immagine);
                arrivo = g_arrivo;
                nuova = true;
            }
        }
        const bool riv = rivediAttivo();
        bool nuovaR = false;
        {
            std::lock_guard<std::mutex> l(g_mRivedi);
            if (g_rivedi->buf[0]) { av_frame_unref(g_rivUltima); av_frame_move_ref(g_rivUltima, g_rivedi); nuovaR = true; }
        }
        // secondo schermo: la finestra la crea e la sposta il thread della finestra, qui si disegna
        if (HWND v = g_esterno; v != esterno) {
            if (esterno) { schermo.chiudiEsterno(); PostMessageW(g_finestra, kEsternoLibero, WPARAM(esterno), 0); }
            esterno = v;
            if (esterno && FAILED(schermo.apriEsterno(esterno))) schermo.chiudiEsterno();
        }
        if (nuova) { vw = f->width; vh = f->height; schermo.carica(f); }
        if (nuovaR) {                                    // immagine rivista: al posto del dal vivo (nella Regia sull'Output)
            schermo.caricaRivisto(g_rivUltima);
            if (imp.obs) spout.invia(schermo.rivistoBGRA());
            g_diretta.aggiungi(g_rivUltima);
            g_tel.aggiungi(g_rivUltima);                 // anche ai telefoni, come il Mac dal 25 dic
        }
        const Schermo::Cosa est = riv ? Schermo::kRivisto : imp.hdmiUscita ? Schermo::kUscita : Schermo::kGrezzo;
        const int w = g_w, h = g_h, dpi = g_dpi;
        if (w < 1 || h < 1) {                            // finestra ridotta a icona: il secondo schermo continua
            if (nuova && esterno) {
                if (imp.hdmiUscita || imp.obs || g_regU.serve() || g_diretta.attiva() || g_tel.guarda()) {
                    schermo.uscita().elabora(f, arrivo);
                    if (imp.obs && !riv) spout.invia(schermo.uscita().tessitura());
                }
            }
            if ((nuova || nuovaR) && esterno) schermo.disegnaEsterno(est);
            continue;
        }

        // l'uscita si calcola solo se serve: finestra in "Output", OBS, secondo schermo, registrazione o replay
        // Regia: Raw e Output affiancati (solo col video)
        const bool regiaSu = vuoleRegia(imp) && stato == Stato::video && vw;
        g_regiaSu = regiaSu;
        const bool serveUscita = nuova && (imp.mostraUscita || regiaSu || imp.obs || (esterno && imp.hdmiUscita) || g_regU.serve() ||
                                           g_diretta.attiva() || g_tel.guarda());
        if (!imp.obs) spout.ferma();
        const bool uscitaPrima = (imp.mostraUscita || regiaSu) && !riv;   // a schermo: si calcola prima di disegnare
        if (serveUscita && uscitaPrima) {
            schermo.uscita().elabora(f, arrivo);
            if (imp.obs) spout.invia(schermo.uscita().tessitura());
        }

        // disposizione (come il Mac dal 16 dic 2026): il video occupa la finestra; il pannello a schede (Tab) sta a
        // destra e lo restringe senza coprirlo. Dati (OSD) e barra comandi stanno sopra il video, solo a schermo.
        const int pw = larghezzaLato(w, dpi);
        const std::wstring avv = avvisoAttuale();
        const RECT area = { 0, 0, w - pw, h };

        const bool video = stato == Stato::video && vw;
        const Stato mostra = video ? Stato::video : stato == Stato::video ? Stato::attesa : stato;
        std::vector<Strato> strati;
        regia::Posti posti;
        if (regiaSu) {
            posti = regia::disponi(area.right, h, dpi);
            strati.push_back({ Strato::grezzo, 0, posti.raw });
            strati.push_back({ riv ? Strato::rivisto : Strato::uscita, 0, posti.out });
            aperturaDa = -1;
            scenaDa = -1;
        } else if (video) {
            strati.push_back({ riv ? Strato::rivisto : imp.mostraUscita ? Strato::uscita : Strato::grezzo, 0, area });
            aperturaDa = -1;                                 // col video l'apertura si interrompe
            scenaDa = -1;
        } else if (area.right > 0 && area.bottom > 0) {
            Scritte q{ mostra, s.cavo, g_permesso, false, L"", L"", false, int(area.right), int(area.bottom), dpi,
                       s.imtap ? std::wstring(s.imtapDove.begin(), s.imtapDove.end()) : std::wstring(),
                       std::wstring(s.nota.begin(), s.nota.end()) };
            q.n3 = !s.imtap && n3SulCavo();
            q.pronto = esito.pronto;
            q.riaggancio = esito.riaggancio;
            q.luce = luce;
            q.luceTesto = luceTesto;
            q.modello = modello;
            q.g3Cavo = modello == L"Goggles 3";
            // schermata animata (come il Mac): si ridisegna a ogni giro, solo mentre non c'è video
            const double tAp = aperturaDa < 0 ? -1 : ora - aperturaDa;
            if (tAp >= attesa::kApertura + 0.6) aperturaDa = -1;
            const bool inApertura = tAp >= 0 && tAp < attesa::kApertura;
            if (!inApertura && scenaDa < 0) scenaDa = ora;
            const attesa::Modo modo = 
                s.imtapDove.rfind("INTEGRA", 0) == 0 ? attesa::cavo :      // l'Integra va solo col cavo
                // goggles sul cavo: si disegna il cavo anche prima che rispondano, non più il Wi-Fi a turno (come il Mac)
                !modello.empty() && (stato == Stato::senzaRete || s.usb || s.imtap) ? attesa::cavo :
                stato == Stato::senzaRete ? attesa::cerca : s.usb || s.imtap ? attesa::cavo : attesa::wifi;
            schermo.caricaCartello(0, attesa::disegna(q.w, q.h, dpi, testiAttesa(q), modo, inApertura ? 0 : ora - scenaDa, tAp));
            strati.push_back({ Strato::cartello, 0, area });
            attendi = inApertura ? 16 : 33;
        }
        if (area.right > 0) {                            // OSD negli angoli, come i goggles (O lo nasconde)
            osd::Dati q;
            q.w = area.right; q.h = h; q.dpi = dpi;
            const Registratore::Stato ru = g_regU.stato(), ro = g_regO.stato(), rf = g_regF.reg.stato();
            const bool rec = ru.registra || ro.registra || rf.registra || g_regN.vuoleRegistrare();
            const int secRec = int(std::max({ ru.secondi, ro.secondi, rf.secondi, g_regN.secondi() }));
            const Diretta::Stato ds = g_diretta.stato();
            const bool lento = g_rallenty.attivo();
            const COLORREF grigio = RGB(199, 199, 199);
            wchar_t t[160];
            if (imp.osd || regiaSu) {               // nella Regia le stesse righe vanno nel riquadro Raw
                const bool cavoTap = s.imtapDove.rfind("127.", 0) == 0 || s.imtapDove.rfind("192.168.60.", 0) == 0;
                const bool integra = s.imtapDove.rfind("INTEGRA", 0) == 0;
                const std::wstring fonte = integra ? L"INTEGRA" : s.imtap ? L"IM-TAP" : L"DJI";
                const std::wstring filo = s.usb || (s.imtap && (cavoTap || integra)) ? L"USB-C" : L"WI-FI";
                switch (stato) {
                case Stato::senzaRete:
                    if (!s.imtap && n3SulCavo()) { q.as = { { L"\u25CF N3: NO DJI LIVEVIEW", kRosso } }; q.pallino = kRosso; }
                    else if (luce >= 2) { q.as = { { L"\u25CF CONNECTING", kGiallo } }; q.pallino = kGiallo; }   // come il Mac
                    else { q.as = { { L"\u25CF NO LINK", kRosso } }; q.pallino = kRosso; }
                    break;
                case Stato::attesa: q.as = { { L"\u25CF LINK " + fonte + L" " + filo + L"  WAITING", kGiallo } }; q.pallino = kGiallo; break;
                case Stato::muto: q.as = { { L"\u25CF LINK " + fonte + L" " + filo + L"  NO VIDEO", kGiallo } }; q.pallino = kGiallo; break;
                case Stato::video: {
                    q.as = { { L"\u25CF LINK " + fonte + L" " + filo, kBianco } };
                    q.pallino = kVerde;
                    const std::string c = s.imtap && !s.codec.empty() ? s.codec : "H.264";
                    swprintf(t, 96, L"%hs %d\u00D7%d", c.c_str(), vw, vh);
                    if (vw) q.as.push_back({ t, grigio });
                    break;
                }
                }
                if (rec) {
                    swprintf(t, 96, L"\u25CF REC %02d:%02d", secRec / 60, secRec % 60);
                    q.ad.push_back({ t, kRosso });
                }
                if (ds.inOnda) {
                    swprintf(t, 96, L"\u25CF LIVE %02d:%02d  %.1f Mb/s", ds.secondi / 60, ds.secondi % 60, ds.mbit);
                    q.ad.push_back({ t, kArancio });
                } else if (ds.attiva) q.ad.push_back({ L"LIVE \u2026", kArancio });
                if (imp.replay && video) {
                    const double rp = g_regU.stato().replay;
                    swprintf(t, 96, L"REPLAY %.0fs%ls", rp, rp >= 29 ? L" READY" : L"");
                    q.ad.push_back({ t, grigio });
                }
                if (lento) q.ad.push_back({ L"SLOW-MO", kGiallo });
                if (video) {
                    swprintf(t, 96, L"%.1f Mb/s", mbit);
                    q.bs.push_back({ t, kBianco });
                    swprintf(t, 96, L"%.0f FPS  LOST %.2f%%", fps, perc);
                    q.bs.push_back({ t, perc > 1 ? kArancio : grigio });
                    if (imp.obs && spout.attivo()) q.bd.push_back({ L"OBS \u25CF", kBianco });
                    swprintf(t, 96, L"DELAY %.0f ms", ritardo * 1e3);
                    q.bd.push_back({ t, q.bd.empty() ? kBianco : grigio });
                    static const wchar_t *stab[3] = { L"STAB OFF", L"STAB INSTANT", L"STAB SMOOTH" };
                    q.bd.push_back({ stab[std::clamp(imp.stab, 0, 2)], grigio });
                }
            }
            if (video) q.avviso = avv;                   // senza video l'avviso sta nella schermata d'attesa
            if (regiaSu) {                               // Regia (come aggiornaRegia del Mac)
                regia::Dati r;
                r.w = area.right; r.h = h; r.dpi = dpi;
                r.rawAlto = q.as; r.pallino = q.pallino; r.rawBasso = q.bs;
                r.avviso = avv;
                if (lento) { r.tally = L"SLOW-MO"; r.tallyFondo = kGiallo; r.tallyTesto = RGB(0, 0, 0); r.bordo = true; r.bordoOut = ds.inOnda ? kRosso : kGiallo; }
                else if (ds.inOnda) { r.tally = L"ON AIR"; r.tallyFondo = kRosso; r.tallyTesto = kBianco; r.bordo = true; r.bordoOut = kRosso; }
                else if (rec) { r.tally = L"REC"; r.tallyFondo = kRosso; r.tallyTesto = kBianco; }
                else { r.tally = L"PROGRAM"; r.tallyFondo = RGB(0, 0, 0); r.tallyAlfa = 153; r.tallyTesto = RGB(191, 191, 191); }
                r.notaOut = ds.inOnda ? L"live" : L"goes to OBS, recording and live";
                static const wchar_t *cosa[4] = { L"Output", L"Original", L"Both files", L"Whole window" };
                const wchar_t *co = cosa[std::clamp(imp.registra, 0, 3)];
                regia::Tasto &tr = r.tasti[0], &tp = r.tasti[1], &tl = r.tasti[2], &tv = r.tasti[3];
                tr.nome = rec ? L"\u25A0 STOP" : L"\u25CF REC"; tr.tasto = L"R"; tr.luce = rec; tr.acceso = kRosso;
                if (rec) swprintf(t, 160, L"\u25CF %02d:%02d \u00B7 %ls", secRec / 60, secRec % 60, co);
                else swprintf(t, 160, L"stopped \u00B7 %ls", co);
                tr.stato = t;
                tp.nome = L"REPLAY"; tp.tasto = L"S"; tp.abilitato = imp.replay;
                swprintf(t, 160, L"saves the last %.0f s", std::min<double>(imp.replaySec, ru.replay));
                tp.stato = imp.replay ? t : L"off (Record tab)";
                int fpsR = g_regU.fpsReplay();
                if (fpsR <= 0) fpsR = int(fps + 0.5);
                tl.nome = L"SLOW-MO"; tl.tasto = L"M"; tl.abilitato = imp.replay; tl.luce = lento; tl.acceso = kGiallo;
                swprintf(t, 160, L"last %.0f s \u00B7 %.0f\u00D7", imp.slowmoSec, Rallenty::fattore(fpsR, imp.slowmo4x));
                tl.stato = lento ? L"\u25B6 playing \u00B7 M = back to live" : t;
                tv.nome = ds.attiva ? L"\u25A0 END LIVE" : L"LIVE"; tv.tasto = L"L"; tv.luce = ds.attiva; tv.acceso = kArancio;
                if (ds.inOnda) swprintf(t, 160, L"\u25CF ON AIR %02d:%02d \u00B7 %.1f Mb/s", ds.secondi / 60, ds.secondi % 60, ds.mbit);
                else if (ds.attiva) swprintf(t, 160, L"connecting\u2026");
                else swprintf(t, 160, L"%ls \u00B7 %g Mbit/s", kServizi[std::clamp(imp.servizio, 0, 3)].nome, imp.kbit / 1000.0);
                tv.stato = t;
                r.audio = ds.attiva ? int(std::clamp(g_diretta.audio.picco(), 0.f, 1.f) * 100) : 0;
                static const wchar_t *stab[3] = { L"off", L"Instant", L"Smooth" };
                const bool cavoTap = s.imtapDove.rfind("127.", 0) == 0 || s.imtapDove.rfind("192.168.60.", 0) == 0;
                swprintf(t, 160, L"\u25CF Goggles %ls    Delay %.0f ms    Stab %ls    OBS %ls    Second screen %ls    Tab settings%ls",
                         s.imtapDove.rfind("INTEGRA", 0) == 0 ? L"INTEGRA USB-C" :
                         s.usb || (s.imtap && cavoTap) ? (s.imtap ? L"IM-TAP USB-C" : L"USB-C") : s.imtap ? L"IM-TAP Wi-Fi" : L"Wi-Fi",
                         ritardo * 1e3, stab[std::clamp(imp.stab, 0, 2)], imp.obs && spout.attivo() ? L"on" : L"off",
                         imp.hdmiSchermo.empty() ? L"off" : imp.hdmiSchermo.c_str(), imp.finestra == 0 ? L"    W OSD" : L"");
                r.stato = t;
                if (!(r == fattoR)) { schermo.caricaCartello(4, regia::disegna(r, posti)); fattoR = r; }
                strati.push_back({ Strato::velina, 4, area });
                {
                    std::lock_guard<std::mutex> l(g_mPan);
                    if (g_strisciaNuova) { schermo.caricaCartello(5, g_cartStriscia); g_strisciaNuova = false; }
                }
                strati.push_back({ Strato::cartello, 5, posti.striscia });
            } else {
                if (!(q == fattoO)) { schermo.caricaCartello(1, osd::disegna(q)); fattoO = q; }
                if (!q.as.empty() || !q.avviso.empty()) strati.push_back({ Strato::velina, 1, area });
            }
        }
        {                                                // barra comandi: la prepara la finestra
            std::lock_guard<std::mutex> l(g_mPan);
            if (g_barraNuova) { schermo.caricaCartello(3, g_cartBarra); barraW = g_cartBarra.w; barraH = g_cartBarra.h; g_barraNuova = false; }
        }
        if (barraW > 0 && area.right >= barraW && !regiaSu) {
            const float alfa = float(std::clamp((g_comandiFino.load() - ora) / 0.4, 0.0, 1.0));
            if (alfa > 0) {
                const int bx = (area.right - barraW) / 2, by = altoBarra(area.right, barraW, barraH, h, dpi);
                Strato st{ Strato::velina, 3, RECT{ bx, by, bx + barraW, by + barraH } };
                st.alfa = alfa;
                strati.push_back(st);
                if (alfa < 1) attendi = 16;              // sfuma
            }
        }
        if (pw > 0) strati.push_back({ Strato::cartello, 2, RECT{ w - pw, 0, w, h } });

        const bool finita = g_prova > 0 && ora - via >= g_prova;
        const bool fotoFinestra = !finita && g_regF.tocca(ora);   // registrazione della finestra: 30 al secondo
        Cartello foto;
        hr = schermo.disegna(w, h, strati, finita || fotoFinestra ? &foto : nullptr);
        if (fotoFinestra && SUCCEEDED(hr)) g_regF.consegna(std::move(foto.px), foto.w, foto.h, ora);
        if (g_regF.vuoleRegistrare()) attendi = std::min<DWORD>(attendi, 15);
        ora = adesso();
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            // scheda video sparita (sospensione, aggiornamento del driver): si riapre
            spout.chiudi();
            hr = schermo.apri(g_finestra);
            if (FAILED(hr)) { PostMessageW(g_finestra, kErrore, WPARAM(hr), 0); break; }
            schermo.uscita().prodotta = prodotta;
            spout.apri(schermo.dispositivo());
            if (esterno && FAILED(schermo.apriEsterno(esterno))) schermo.chiudiEsterno();
            fattoO = {}; fattoR = {}; ver = -1;
            {
                std::lock_guard<std::mutex> l(g_mPan);
                g_panNuovo = true; g_barraNuova = !g_cartBarra.px.empty(); g_strisciaNuova = !g_cartStriscia.px.empty();
            }
            if (f->buf[0]) schermo.carica(f);
            SetEvent(g_sveglia);
            continue;
        }
        // con il video grezzo a schermo l'uscita si calcola dopo: il pilota non aspetta
        if (serveUscita && !uscitaPrima) {
            schermo.uscita().elabora(f, arrivo);
            if (imp.obs && !riv) spout.invia(schermo.uscita().tessitura());
        }
        if ((nuova || nuovaR) && esterno) schermo.disegnaEsterno(est);
        if (nuova && !riv) {
            const double r = ora - arrivo;
            ritardo = ritardo == 0 ? r : ritardo * 0.97 + r * 0.03;
            disegnate++;
            if (g_prova > 0) { std::lock_guard<std::mutex> l(g_misure.m); g_misure.schermo.push_back(r); }
        }
        if (finita) {
            scriviProva(s, disegnate, ora - via, vw, vh);
            salvaBmp(g_provaFile + L".bmp", foto);
            PostMessageW(g_finestra, kFineProva, 0, 0);
            break;
        }
    }
    av_frame_free(&f);
    av_frame_free(&g_rivUltima);
    spout.chiudi();
    schermo.chiudi();
    SetThreadExecutionState(ES_CONTINUOUS);
    CoUninitialize();
}

// --- finestra

Pannello g_pan;                          // solo thread della finestra
regia::Striscia g_striscia;              // striscia del replay della Regia (solo thread della finestra)
bool g_strisciaPresa = false;            // si sta trascinando sulla striscia
double g_ripartiFa = -1;                 // slow-mo da far ripartire da qui (clic sulla striscia durante uno slow-mo)
bool g_daSalvare = false;
int g_recMostrato = -1;

void aggiornaPannello() {
    g_pan.aperto = g_barra;
    const int pw = larghezzaLato(g_w, g_dpi);
    if (pw < 1 || g_h < 1) return;
    Cartello c = g_pan.disegna(pw, g_h, g_dpi);
    {
        std::lock_guard<std::mutex> l(g_mPan);
        g_cartPan = std::move(c);
        g_panNuovo = true;
    }
    SetEvent(g_sveglia);
}

// --- secondo schermo (HDMI)

struct SchermoEst { std::wstring nome; RECT r; };

/// Nomi "veri" degli schermi (es. "DELL U2720Q"), dal registro dei collegamenti di Windows.
std::wstring nomeAmichevole(const wchar_t *dispositivo) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return L"";
    std::vector<DISPLAYCONFIG_PATH_INFO> pp(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> mm(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, pp.data(), &nm, mm.data(), nullptr) != ERROR_SUCCESS) return L"";
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME sn = {};
        sn.header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof sn, pp[i].sourceInfo.adapterId, pp[i].sourceInfo.id };
        if (DisplayConfigGetDeviceInfo(&sn.header) != ERROR_SUCCESS || wcscmp(sn.viewGdiDeviceName, dispositivo) != 0) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME tn = {};
        tn.header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof tn, pp[i].targetInfo.adapterId, pp[i].targetInfo.id };
        if (DisplayConfigGetDeviceInfo(&tn.header) == ERROR_SUCCESS && tn.monitorFriendlyDeviceName[0]) return tn.monitorFriendlyDeviceName;
    }
    return L"";
}

/// Schermi collegati tranne quello dove sta la finestra di IM-LINK (come sul Mac).
std::vector<SchermoEst> schermiEsterni() {
    std::vector<std::pair<HMONITOR, RECT>> tutti;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT r, LPARAM p) -> BOOL {
        reinterpret_cast<std::vector<std::pair<HMONITOR, RECT>> *>(p)->push_back({ m, *r });
        return TRUE;
    }, LPARAM(&tutti));
    const HMONITOR mio = MonitorFromWindow(g_finestra, MONITOR_DEFAULTTONEAREST);
    std::vector<SchermoEst> v;
    int n = 1;
    for (const auto &[m, r] : tutti) {
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(m, &mi);
        std::wstring nome = nomeAmichevole(mi.szDevice);
        if (nome.empty()) nome = L"Screen " + std::to_wstring(n);
        n++;
        if (m == mio && !g_hdmiProva) continue;
        for (const SchermoEst &e : v) if (e.nome == nome) { nome += L" (" + std::wstring(mi.szDevice + 4) + L")"; break; }
        v.push_back({ nome, mi.rcMonitor });
    }
    return v;
}

LRESULT CALLBACK messaggiEsterno(HWND f, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SETCURSOR: SetCursor(nullptr); return TRUE;            // niente freccia sopra il video
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: ValidateRect(f, nullptr); SetEvent(g_sveglia); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_CLOSE: return 0;                                         // si spegne dal pannello
    case WM_KEYDOWN: PostMessageW(g_finestra, m, w, l); return 0;
    }
    return DefWindowProcW(f, m, w, l);
}

HWND g_estFinestra = nullptr;            // solo thread della finestra

/// Apre, sposta o chiude la finestra del secondo schermo secondo il pannello e gli schermi collegati.
void aggiornaEsterno() {
    const std::vector<SchermoEst> v = schermiEsterni();
    std::vector<std::wstring> nomi;
    for (const SchermoEst &e : v) nomi.push_back(e.nome);
    if (g_hdmiProva) for (const SchermoEst &e : v) fprintf(stderr, "schermo: %ls\n", e.nome.c_str());
    if (nomi != g_pan.schermi) { g_pan.schermi = nomi; aggiornaPannello(); }
    const SchermoEst *scelto = nullptr;
    for (const SchermoEst &e : v) if (!g_pan.imp.hdmiSchermo.empty() && e.nome == g_pan.imp.hdmiSchermo) scelto = &e;
    if (!scelto) { g_esterno = nullptr; SetEvent(g_sveglia); return; }   // il disegno la libera (kEsternoLibero)
    const RECT &r = scelto->r;
    if (!g_estFinestra) {
        g_estFinestra = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"IMLINKEsterno", L"IM-LINK Win HDMI",
                                        WS_POPUP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                                        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!g_estFinestra) return;
    }
    SetWindowPos(g_estFinestra, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    g_esterno = g_estFinestra;
    SetEvent(g_sveglia);
}


/// Indirizzo da dare al ricevitore secondo la sorgente scelta (IM-TAP: "HOST:PORTA" o "auto").
std::string indirizzoFlusso(const Impostazioni &i) {
    if (i.integra) return integraScollegata() ? Ricevitore::kIntegraOff : Ricevitore::kIntegra;
    if (i.autoUsb) return "127.0.0.1:5901";     // Auto: solo cavo (adb), mai un indirizzo Wi-Fi rimasto salvato
    return i.imtapIndirizzo;
}

// Barra dei menu sotto il titolo: sorgente e "Disconnect goggles" sempre visibili, anche col pannello chiuso (chiesto da
// Ivan il 21 dic 2026; sul Mac stanno nella barra del titolo). Non copre il video. A schermo intero sparisce.
constexpr UINT kMenuSorgente = 4100, kMenuScollega = 4200, kMenuSupporto = 4300;
HMENU g_menu = nullptr, g_menuSorgenti = nullptr;
std::wstring g_menuTesto[3];             // testi disegnati a mano: scuri come l'app
void aggiornaMenu() {
    const bool integra = g_pan.imp.imtap && g_pan.imp.integra;
    const std::vector<std::wstring> v = g_pan.sorgenti();
    const int s = std::clamp(g_pan.sorgente(), 0, int(v.size()) - 1);
    // G3 / N3 · IM-TAP: in alto il nome dei goggles collegati, come sul Mac
    std::wstring nome = g_pan.imp.imtap && !g_pan.imp.integra ? (n3SulCavo() ? L"N3 \u00B7 IM-TAP" : L"G3 \u00B7 IM-TAP") : v[size_t(s)];
    if (g_pan.imp.autoUsb)                                   // Auto: si vede anche cosa ha scelto
        nome = autoScelta() < 0 ? L"Auto (USB)" : L"Auto \u00B7 " + (g_pan.imp.imtap ? (g_pan.imp.integra ? std::wstring(L"INTEGRA \u00B7 IM-TAP") : nome)
                                                                                 : std::wstring(L"G3 \u00B7 DJI liveview"));
    const std::wstring t0 = L"Source:  " + nome + L"  \u25BE";
    const std::wstring t1 = !integra ? L"" : integraScollegata() ? L"Connect goggles" : L"Disconnect goggles";
    if (g_menu && t0 == g_menuTesto[0] && t1 == g_menuTesto[1]) return;
    if (!g_menu) {
        g_menu = CreateMenu();
        g_menuSorgenti = CreatePopupMenu();
        for (size_t i = 0; i < v.size(); i++) AppendMenuW(g_menuSorgenti, MF_STRING, kMenuSorgente + UINT(i), v[i].c_str());
        static HBRUSH fondo = CreateSolidBrush(RGB(28, 28, 30));
        MENUINFO mi = { sizeof mi };
        mi.fMask = MIM_BACKGROUND;
        mi.hbrBack = fondo;
        SetMenuInfo(g_menu, &mi);
    }
    g_menuTesto[0] = t0;
    g_menuTesto[1] = t1;
    CheckMenuRadioItem(g_menuSorgenti, kMenuSorgente, kMenuSorgente + UINT(v.size()) - 1, kMenuSorgente + UINT(s), MF_BYCOMMAND);
    // si rifanno le due voci: così Windows rimisura la larghezza
    while (GetMenuItemCount(g_menu) > 0) RemoveMenu(g_menu, 0, MF_BYPOSITION);
    AppendMenuW(g_menu, MF_OWNERDRAW | MF_POPUP, UINT_PTR(g_menuSorgenti), reinterpret_cast<LPCWSTR>(ULONG_PTR(1)));
    if (!t1.empty()) AppendMenuW(g_menu, MF_OWNERDRAW, kMenuScollega, reinterpret_cast<LPCWSTR>(ULONG_PTR(2)));
    g_menuTesto[2] = L"Support IM-LINK";                    // + la tazza, disegnata con Segoe UI Emoji             // apre buymeacoffee.com/imfpv, solo se premuto
    AppendMenuW(g_menu, MF_OWNERDRAW, kMenuSupporto, reinterpret_cast<LPCWSTR>(ULONG_PTR(3)));
    if (g_finestra && !g_intero) {
        DrawMenuBar(g_finestra);
        // le voci sono disegnate a mano: senza questo, un cambio venuto dal timer (G3 / N3 sul cavo) resta invisibile
        RedrawWindow(g_finestra, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_NOCHILDREN);
    }
}
HFONT fontMenu() {
    NONCLIENTMETRICSW n = { sizeof n };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof n, &n, 0, UINT(g_dpi));
    return CreateFontIndirectW(&n.lfMenuFont);
}
bool misuraMenu(MEASUREITEMSTRUCT *m) {
    if (m->CtlType != ODT_MENU || m->itemData < 1 || m->itemData > 3) return false;
    const std::wstring &t = g_menuTesto[m->itemData - 1];
    HDC dc = GetDC(nullptr);
    HFONT f = fontMenu();
    HGDIOBJ v = SelectObject(dc, f);
    SIZE z = {};
    GetTextExtentPoint32W(dc, t.c_str(), int(t.size()), &z);
    SelectObject(dc, v);
    DeleteObject(f);
    ReleaseDC(nullptr, dc);
    m->itemWidth = UINT(z.cx + MulDiv(m->itemData == 3 ? 30 : 8, g_dpi, 96));   // 3: posto per la tazza
    m->itemHeight = UINT(z.cy + MulDiv(8, g_dpi, 96));
    return true;
}
bool disegnaMenu(const DRAWITEMSTRUCT *d) {
    if (d->CtlType != ODT_MENU || d->itemData < 1 || d->itemData > 3) return false;
    const bool acceso = d->itemState & (ODS_SELECTED | ODS_HOTLIGHT);
    HBRUSH b = CreateSolidBrush(acceso ? RGB(72, 72, 74) : RGB(28, 28, 30));
    FillRect(d->hDC, &d->rcItem, b);
    DeleteObject(b);
    HFONT f = fontMenu();
    HGDIOBJ v = SelectObject(d->hDC, f);
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, d->itemData == 2 ? RGB(254, 212, 1) : d->itemData == 3 ? RGB(160, 160, 165) : RGB(235, 235, 235));
    RECT r = d->rcItem;
    if (d->itemData == 3) {                              // tazza ☕: Segoe UI non ce l'ha
        r.right -= MulDiv(20, g_dpi, 96);
        DrawTextW(d->hDC, g_menuTesto[2].c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
        NONCLIENTMETRICSW n = { sizeof n };
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof n, &n, 0, UINT(g_dpi));
        LOGFONTW lf = n.lfMenuFont;
        wcscpy_s(lf.lfFaceName, L"Segoe UI Emoji");
        HFONT e = CreateFontIndirectW(&lf);
        SelectObject(d->hDC, e);
        RECT rt = d->rcItem;
        rt.left = r.right + MulDiv(4, g_dpi, 96);
        DrawTextW(d->hDC, L"\u2615", 1, &rt, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(d->hDC, f);
        DeleteObject(e);
    } else DrawTextW(d->hDC, g_menuTesto[d->itemData - 1].c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
    SelectObject(d->hDC, v);
    DeleteObject(f);
    return true;
}


void applica() {
    {
        std::lock_guard<std::mutex> l(g_mImp);
        g_imp = g_pan.imp;
        g_impVer++;
    }
    g_regU.replay(g_pan.imp.replay);
    if (g_rx && !g_tapProva && (g_pan.imp.imtap != g_rx->imtapAcceso() || indirizzoFlusso(g_pan.imp) != g_tapIndirizzo)) {
        g_tapIndirizzo = indirizzoFlusso(g_pan.imp);
        g_rx->imtap(g_pan.imp.imtap, g_tapIndirizzo);
        Registratore::bitrate = g_pan.imp.imtap ? 50000000 : 20000000;
    }
    static ImpAudio audioPrima;
    if (const ImpAudio a = audioDa(g_pan.imp); a != audioPrima) { audioPrima = a; if (g_diretta.attiva()) g_diretta.audioCambiato(a); }
    g_daSalvare = true;                  // si scrive sul disco con calma (orologio), non a ogni passo del cursore
    aggiornaPannello();
    aggiornaEsterno();
    aggiornaMenu();
}

void premiRec() {
    if (g_regU.vuoleRegistrare() || g_regO.vuoleRegistrare() || g_regN.vuoleRegistrare() || g_regF.vuoleRegistrare()) {
        g_regU.registra(false);
        g_regO.registra(false);
        g_regN.registra(false);
        g_regF.ferma();
        return;
    }
    const int r = g_pan.imp.registra;
    if (r == 3) { g_regF.avvia(); SetEvent(g_sveglia); return; }
    const bool tap = g_rx && g_rx->imtapAcceso();     // IM-TAP: l'originale è il flusso del drone copiato
    if (r == 0 || r == 2) g_regU.registra(true, true);
    if (r == 1 || r == 2) { if (tap) g_regN.registra(true); else g_regO.registra(true, r == 1); }
}

void premiReplay() {
    if (!g_pan.imp.replay) { avviso(L"Replay is off: turn on \u201cKeep the last 60 s\u201d in the Record tab"); return; }
    const int sec = g_pan.imp.replaySec;
    wchar_t t[80];
    swprintf(t, 80, L"Saving the last %.0f s\u2026", std::min<double>(sec, std::round(g_regU.stato().replay)));
    avviso(t);
    g_regU.salvaReplay(sec);
}

/// Shift+S o "SAVE CLIP" sulla striscia: salva solo il pezzo del riquadro giallo, a velocità normale.
void salvaClip() {
    if (!g_pan.imp.replay) { avviso(L"Replay is off: turn on \u201cKeep the last 60 s\u201d in the Record tab"); return; }
    wchar_t t[80];
    swprintf(t, 80, L"Saving the clip: %.0f s\u2026", g_striscia.lungo);
    avviso(t);
    g_regU.salvaTratto(g_striscia.scelto, g_striscia.lungo, "clip");
}

/// Tasto M: replay al rallentatore degli ultimi secondi (di nuovo M: dal vivo). fa >= 0: dal punto scelto sulla
/// striscia della Regia (secondi fa); se uno slow-mo è in corso si ferma e riparte da lì.
void rallentaDa(double fa) {
    if (g_rallenty.attivo()) {
        g_rallenty.ferma();
        if (fa >= 0) { g_ripartiFa = fa; SetTimer(g_finestra, kRiparti, 200, nullptr); }
        return;
    }
    if (!g_pan.imp.replay) { avviso(L"Slow-mo needs Replay: turn on \u201cKeep the last 60 s\u201d in the Record tab"); return; }
    auto c = std::make_unique<CopiaReplay>();
    const double lungo = g_pan.imp.slowmoSec;
    const bool ok = fa < 0 ? g_regU.ultimi(lungo, *c) : g_regU.tratto(fa, lungo, *c);
    if (!ok || c->pacchetti.size() <= 10) { avviso(L"Nothing to replay yet"); return; }
    if (g_prova > 0) fprintf(stderr, "slow-mo da %.1f s fa per %.0f s: %d pacchetti, primo pts %lld, da %lld, a %lld, ultimo %lld\n", fa,
                             lungo, int(c->pacchetti.size()), (long long)c->pacchetti.front()->pts, (long long)c->daPts,
                             (long long)c->aPts, (long long)c->pacchetti.back()->pts);
    const int fps = c->fps;
    const double k = Rallenty::fattore(fps, g_pan.imp.slowmo4x);
    g_rallenty.mostra = consegnaRivedi;
    g_rallenty.fine = [k, fps](int n, double d) {
        avviso(L"Live");
        if (g_prova > 0) fprintf(stderr, "rallentatore: %d immagini in %.1f s (%.1f fps mostrati), fattore %.0f, sorgente %d fps\n",
                                 n, d, n / std::max(d, 0.001), k, fps);
        SetEvent(g_sveglia);
    };
    if (!g_rallenty.avvia(std::move(c), k)) { avviso(L"Slow-mo is not available for this video"); return; }
    wchar_t t[120];
    swprintf(t, 120, L"SLOW-MO %.0f\u00D7 (%d \u2192 %.0f fps)  \u00B7  M = back to live", k, fps, fps / k);
    avviso(t);
}
/// SLOW-MO / M: se il riquadro giallo è stato spostato a mano sulla striscia parte da lì, altrimenti dagli ultimi secondi.
void premiRallenty() {
    const double da = g_striscia.sceltaManuale ? g_striscia.scelto : -1;
    g_striscia.sceltaManuale = false;
    rallentaDa(da);
}

/// Tasto B: segnalino sulla striscia del replay, per ritrovare il momento e mandarlo in slow-mo.
void aggiornaStriscia();
void segnaMomento() {
    if (!g_pan.imp.replay) { avviso(L"Markers need Replay: turn on \u201cKeep the last 60 s\u201d in the Record tab"); return; }
    g_striscia.segna(adesso());
    avviso(L"Marked \u00B7 click the white flag on the replay strip for slow-mo");
    aggiornaStriscia();
}






void schermoIntero(HWND f) {
    static WINDOWPLACEMENT posto = { sizeof(WINDOWPLACEMENT) };
    const LONG_PTR stile = GetWindowLongPtrW(f, GWL_STYLE);
    if (!g_intero) {
        MONITORINFO m = { sizeof m };
        if (!GetWindowPlacement(f, &posto) ||
            !GetMonitorInfoW(MonitorFromWindow(f, MONITOR_DEFAULTTONEAREST), &m)) return;
        SetMenu(f, nullptr);
        g_intero = true;                         // il pannello resta com'era (Tab lo apre e lo chiude)
        SetWindowLongPtrW(f, GWL_STYLE, stile & ~LONG_PTR(WS_OVERLAPPEDWINDOW));
        SetWindowPos(f, HWND_TOP, m.rcMonitor.left, m.rcMonitor.top, m.rcMonitor.right - m.rcMonitor.left,
                     m.rcMonitor.bottom - m.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    } else {
        g_intero = false;
        SetWindowLongPtrW(f, GWL_STYLE, stile | WS_OVERLAPPEDWINDOW);
        SetMenu(f, g_menu);
        SetWindowPlacement(f, &posto);
        SetWindowPos(f, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

// --- diretta

std::string g_provaDiretta;              // solo prove: --prova-diretta URL (server locale, chiave finta)

std::string utf8(const std::wstring &w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(size_t(std::max(n, 1)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, u.data(), n, nullptr, nullptr);
    u.resize(size_t(std::max(n - 1, 0)));
    return u;
}

/// Finestrella per incollare la chiave (e, per "Custom", il server). La chiave non si mostra mai.
struct FinChiave { HWND server = nullptr, chiave = nullptr; int esito = 0; std::wstring srv; std::string k; };

LRESULT CALLBACK messaggiChiave(HWND f, UINT m, WPARAM w, LPARAM l) {
    auto *d = reinterpret_cast<FinChiave *>(GetWindowLongPtrW(f, GWLP_USERDATA));
    switch (m) {
    case WM_COMMAND:
        if (!d) break;
        if (LOWORD(w) == IDOK || LOWORD(w) == 3) {
            if (d->server) {
                wchar_t t[1024] = L"";
                GetWindowTextW(d->server, t, 1024);
                d->srv = t;
            }
            const int n = GetWindowTextLengthW(d->chiave);
            std::wstring k(size_t(n) + 1, L'\0');
            GetWindowTextW(d->chiave, k.data(), n + 1);
            k.resize(size_t(n));
            while (!k.empty() && iswspace(k.back())) k.pop_back();           // spazi copiati per sbaglio
            while (!k.empty() && iswspace(k.front())) k.erase(k.begin());
            d->k = utf8(k);
            SecureZeroMemory(k.data(), k.size() * sizeof(wchar_t));
            SetWindowTextW(d->chiave, L"");
            d->esito = LOWORD(w) == IDOK ? 1 : 2;                          // 2 = togli la chiave
            DestroyWindow(f);
        } else if (LOWORD(w) == IDCANCEL) DestroyWindow(f);
        return 0;
    case WM_CLOSE: DestroyWindow(f); return 0;
    case WM_CTLCOLORSTATIC: SetBkMode(HDC(w), TRANSPARENT); return LRESULT(GetSysColorBrush(COLOR_WINDOW));
    }
    return DefWindowProcW(f, m, w, l);
}

/// true se salvata o tolta
bool finestraChiave(HWND padre) {
    const int s = g_pan.imp.servizio;
    const bool mio = kServizi[s].server[0] == 0;
    const std::wstring nome = kServizi[s].nome;
    const bool ce = !chiavi::leggi(nome).empty();
    const int dpi = g_dpi;
    auto k = [dpi](int v) { return MulDiv(v, dpi, 96); };
    HFONT font = CreateFontW(-k(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    const int W = k(460), H = k(mio ? 230 : 170);
    RECT pr;
    GetWindowRect(padre, &pr);
    HWND f = CreateWindowExW(WS_EX_DLGMODALFRAME, L"IMLINKChiave", (L"Stream key — " + nome).c_str(),
                             WS_POPUP | WS_CAPTION | WS_SYSMENU, (pr.left + pr.right - W) / 2, (pr.top + pr.bottom - H) / 2,
                             W, H, padre, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!f) { DeleteObject(font); return false; }
    FinChiave d;
    SetWindowLongPtrW(f, GWLP_USERDATA, LONG_PTR(&d));
    RECT cr;
    GetClientRect(f, &cr);
    const int x = k(16), lw = cr.right - 2 * x;
    int y = k(14);
    auto testo = [&](const wchar_t *t, int a) {
        HWND h = CreateWindowExW(0, L"STATIC", t, WS_CHILD | WS_VISIBLE, x, y, lw, a, f, nullptr, nullptr, nullptr);
        SendMessageW(h, WM_SETFONT, WPARAM(font), TRUE);
        y += a;
    };
    auto campo = [&](DWORD stile) {
        HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | stile,
                                 x, y, lw, k(26), f, nullptr, nullptr, nullptr);
        SendMessageW(h, WM_SETFONT, WPARAM(font), TRUE);
        y += k(26) + k(10);
        return h;
    };
    if (mio) {
        testo(L"Server (rtmp:// or rtmps://):", k(20));
        d.server = campo(0);
        SetWindowTextW(d.server, g_pan.imp.serverMio.c_str());
    }
    testo(ce ? L"A key is saved. Paste a new one to replace it:" : L"Paste the stream key from your live page:", k(20));
    d.chiave = campo(ES_PASSWORD);
    SendMessageW(d.chiave, EM_SETCUEBANNER, TRUE, LPARAM(ce ? L"(saved key kept if left empty)" : L"stream key"));
    testo(L"Kept in Windows Credential Manager only.", k(20));
    y += k(8);
    const int bw = k(96), bh = k(28);
    auto bottone = [&](const wchar_t *t, int id, int bx, DWORD stile) {
        HWND h = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | stile, bx, y, bw, bh, f,
                                 HMENU(INT_PTR(id)), nullptr, nullptr);
        SendMessageW(h, WM_SETFONT, WPARAM(font), TRUE);
    };
    bottone(L"Save", IDOK, cr.right - x - 2 * bw - k(8), BS_DEFPUSHBUTTON);
    bottone(L"Cancel", IDCANCEL, cr.right - x - bw, 0);
    if (ce) bottone(L"Remove key", 3, x, 0);
    EnableWindow(padre, FALSE);
    ShowWindow(f, SW_SHOW);
    SetFocus(mio && g_pan.imp.serverMio.empty() ? d.server : d.chiave);
    MSG m;
    while (IsWindow(f) && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(f, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    EnableWindow(padre, TRUE);
    SetForegroundWindow(padre);
    DeleteObject(font);
    bool fatto = false;
    if (d.esito == 1) {
        if (mio) { g_pan.imp.serverMio = d.srv; g_daSalvare = true; fatto = true; }
        if (!d.k.empty()) {
            if (chiavi::scrivi(nome, d.k)) { avviso(L"Stream key saved for " + nome); fatto = true; }
            else MessageBoxW(padre, L"The key could not be saved in Windows Credential Manager.", kTitolo, MB_OK | MB_ICONERROR);
        }
    } else if (d.esito == 2) {
        chiavi::scrivi(nome, {});
        avviso(L"Stream key removed for " + nome);
        fatto = true;
    }
    SecureZeroMemory(d.k.data(), d.k.size());
    return fatto;
}

void premiVai(HWND f) {
    if (g_diretta.attiva()) {
        if (MessageBoxW(f, L"End the live stream?", kTitolo, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) g_diretta.ferma();
        return;
    }
    const Impostazioni &i = g_pan.imp;
    const std::wstring nome = kServizi[i.servizio].nome;
    std::string server = g_provaDiretta.empty() ? std::string(kServizi[i.servizio].server) : g_provaDiretta;
    if (server.empty()) server = utf8(i.serverMio);
    std::string chiave = g_provaDiretta.empty() ? chiavi::leggi(nome) : std::string();
    if (g_provaDiretta.empty() && (server.empty() || chiave.empty())) {
        if (!finestraChiave(f)) return;
        server = kServizi[i.servizio].server[0] ? std::string(kServizi[i.servizio].server) : utf8(g_pan.imp.serverMio);
        chiave = chiavi::leggi(nome);
        if (server.empty() || chiave.empty()) return;
    }
    if (server.rfind("rtmp://", 0) != 0 && server.rfind("rtmps://", 0) != 0) {
        MessageBoxW(f, L"The server must start with rtmp:// or rtmps://", kTitolo, MB_OK | MB_ICONWARNING);
        return;
    }
    if (g_provaDiretta.empty()) {
        wchar_t t[256];
        swprintf(t, 256, L"Go live on %ls at %g Mbit/s?\n\nEverything shown in Output goes out, with microphone and music if set.",
                 nome.c_str(), i.kbit / 1000.0);
        if (MessageBoxW(f, t, kTitolo, MB_OKCANCEL | MB_ICONQUESTION) != IDOK) { SecureZeroMemory(chiave.data(), chiave.size()); return; }
    }
    int w, h;
    dimensioni(i.formato, w, h);
    g_diretta.avvia(server, chiave, i.kbit, w, h, audioDa(i));
    SecureZeroMemory(chiave.data(), chiave.size());
}

/// Stato della diretta nel pannello; true se è cambiato.
bool statoDiretta() {
    const Diretta::Stato d = g_diretta.stato();
    std::wstring t = d.testo;
    if (d.inOnda) { wchar_t x[64]; swprintf(x, 64, L"● On air %d:%02d", d.secondi / 60, d.secondi % 60); t = x; }
    const float liv = d.attiva ? g_diretta.audio.picco() : 0.f;
    const bool cambiato = d.attiva != g_pan.inDiretta || d.inOnda != g_pan.inOnda || t != g_pan.statoDiretta ||
                          std::fabs(liv - g_pan.livello) > 0.01f;
    g_pan.inDiretta = d.attiva; g_pan.inOnda = d.inOnda; g_pan.statoDiretta = t; g_pan.livello = liv;
    return cambiato;
}

/// Stato della condivisione ai telefoni nel pannello; true se è cambiato (l'indirizzo cambia se il PC cambia rete).
bool aggiornaTelefoni() {
    const bool a = g_tel.acceso();
    const int n = g_tel.quanti();
    const std::string i = g_tel.indirizzo(), e = g_tel.errore();
    if (a == g_pan.telAcceso && n == g_pan.telQuanti && i == g_pan.telIndirizzo && e == g_pan.telErrore) return false;
    g_pan.telAcceso = a; g_pan.telQuanti = n; g_pan.telIndirizzo = i; g_pan.telErrore = e;
    return true;
}

/// Dà al PC l'indirizzo 192.168.60.1 sulla scheda del cavo, con netsh da amministratore (Windows chiede il
/// permesso). Come New-NetIPAddress a mano: resta salvato per quella scheda. Per toglierlo, da amministratore:
/// netsh interface ipv4 set address name=NUMERO source=dhcp
void impostaCavo(HWND f, unsigned long indice) {
    std::thread([f, indice] {
        wchar_t p[160];
        swprintf(p, 160, L"interface ipv4 set address name=%lu source=static address=192.168.60.1 mask=255.255.255.0", indice);
        SHELLEXECUTEINFOW e = { sizeof e };
        e.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        e.hwnd = f;
        e.lpVerb = L"runas";
        e.lpFile = L"netsh.exe";
        e.lpParameters = p;
        e.nShow = SW_HIDE;
        if (ShellExecuteExW(&e) && e.hProcess) {
            WaitForSingleObject(e.hProcess, 15000);
            CloseHandle(e.hProcess);
            Sleep(5000);           // il ricevitore controlla le schede ogni secondo
        }
        g_permesso = 2;            // se il cavo è pronto non si vede; se no compare "premi C"
        SetEvent(g_sveglia);
    }).detach();
}

// --- barra comandi sopra il video e suggerimenti (come mac/app/main.swift, creaComandi e BottoneOSD)

enum IdComando {
    cRec = 1, cReplay, cLento,
    cLive, cVista, cRegia, cPannello
};
std::vector<osd::Voce> g_voci;           // solo thread della finestra
osd::Barra g_barraFatta;
int g_barraDpi = 0;
HWND g_sugg = nullptr;                   // suggerimento (tooltip) che compare col mouse fermo
std::wstring g_suggTesto;
POINT g_ultimoMouse = { -1, -1 };

bool registraOra() {
    return g_regU.vuoleRegistrare() || g_regO.vuoleRegistrare() || g_regN.vuoleRegistrare() || g_regF.vuoleRegistrare();
}

void aggiornaComandi() {
    const bool rec = registraOra(), dir = g_diretta.attiva(), rp = g_pan.imp.replay, lento = g_rallenty.attivo();
    std::vector<osd::Voce> v;
    v.push_back({ cRec, rec ? L"\u25A0 Stop" : L"\u25CF Rec", L"R", L"Start/stop recording", rec ? kRosso : kBianco });
    v.push_back({ cReplay, L"Replay", L"S", L"Save the last seconds (10, 20, 30 or 60: pick it on the Regia strip)", kBianco, rp });
    v.push_back({ cLento, lento ? L"\u25A0 Live" : L"Slow-mo", L"M",
                  L"Slow-motion replay of the last seconds (length: left edge of the yellow box in Regia). Press again to go back to live.",
                  lento ? kGiallo : kBianco, rp || lento });
    v.push_back({ cLive, dir ? L"\u25A0 End live" : L"Live", L"L", L"Go live / end live (set it up in the Live tab)", dir ? kArancio : kBianco, true, true });
    v.push_back({ cVista, g_pan.imp.mostraUscita ? L"Output" : L"Raw", L"U",
                  L"What the window shows. Fly with Raw: it has the lowest delay. Output is what OBS, recording and replay get." });
    if (g_pan.imp.finestra == 0)
        v.push_back({ cRegia, L"Regia", L"W", L"Switch to Regia: Raw and Output side by side, replay strip, big buttons" });
    v.push_back({ cPannello, L"\u2699", L"Tab", L"Settings", g_barra ? kGiallo : kBianco, true, true });
    if (v == g_voci && g_barraDpi == g_dpi) return;
    g_voci = v; g_barraDpi = g_dpi;
    g_barraFatta = osd::disegnaBarra(v, g_dpi);
    {
        std::lock_guard<std::mutex> l(g_mPan);
        g_cartBarra = g_barraFatta.c;
        g_barraNuova = true;
    }
    SetEvent(g_sveglia);
}

/// Dove sta la barra comandi nella finestra (stesso calcolo del thread del disegno).
RECT rettBarra() {
    if (g_regiaSu) return {};                // nella Regia ci sono i tasti grandi
    const int pw = larghezzaLato(g_w, g_dpi);
    const int aw = g_w - pw, bw = g_barraFatta.c.w, bh = g_barraFatta.c.h;
    if (bw <= 0 || aw < bw) return {};
    const int bx = (aw - bw) / 2, by = altoBarra(aw, bw, bh, g_h, g_dpi);
    return { bx, by, bx + bw, by + bh };
}
bool barraVisibile() { const RECT r = rettBarra(); return r.right > r.left && adesso() < g_comandiFino.load() - 0.3; }
void mostraComandi() {                   // si nasconde dopo 3 s senza movimenti del mouse
    if (adesso() >= g_comandiFino.load()) SetEvent(g_sveglia);
    g_comandiFino = adesso() + 3.4;
}

/// Tab (o D): apre o chiude il pannello a schede; la finestra resta della stessa misura, il video si restringe.
void pannelloSiNo() {
    g_barra = !g_barra;
    g_pan.imp.pannello = g_barra;
    g_daSalvare = true;
    aggiornaPannello();
    aggiornaComandi();
    SetEvent(g_sveglia);
}

void nascondiSuggerimento(HWND f) {
    KillTimer(f, kSuggerimento);
    if (!g_sugg) return;
    TOOLINFOW ti = { sizeof ti };
    ti.hwnd = f; ti.uId = 1;
    SendMessageW(g_sugg, TTM_TRACKACTIVATE, FALSE, LPARAM(&ti));
}

regia::Posti postiRegia();
int tastoRegia(const regia::Posti &q, POINT p);
/// Mouse fermo su un pulsante della barra o su una riga del pannello: dopo poco compare il suggerimento.
void suggerisci(HWND f, POINT p) {
    std::wstring t;
    const RECT rb = rettBarra();
    const int pw = larghezzaLato(g_w, g_dpi);
    if (g_regiaSu && p.x < g_w - pw) {
        const regia::Posti q = postiRegia();
        if (PtInRect(&q.striscia, p)) { if (const wchar_t *a = g_striscia.aiuto(p.x - q.striscia.left, p.y - q.striscia.top)) t = a; }
        else if (PtInRect(&q.audio, p)) t = regia::aiutoTasto(4);
        else if (const int i = tastoRegia(q, p); i >= 0) t = regia::aiutoTasto(i);
    } else if (barraVisibile() && PtInRect(&rb, p)) {
        for (const auto &z : g_barraFatta.zone)
            if (p.x >= rb.left + z.r.left && p.x < rb.left + z.r.right) { t = z.aiuto; break; }
    } else {
        const int x0 = g_w - larghezzaLato(g_w, g_dpi);
        if (p.x >= x0) if (const wchar_t *a = g_pan.aiuto(p.x - x0, p.y)) t = a;
    }
    if (t == g_suggTesto) return;
    g_suggTesto = t;
    nascondiSuggerimento(f);
    if (!t.empty()) SetTimer(f, kSuggerimento, 600, nullptr);
}

void mostraSuggerimento(HWND f) {
    KillTimer(f, kSuggerimento);
    if (!g_sugg || g_suggTesto.empty()) return;
    TOOLINFOW ti = { sizeof ti };
    ti.hwnd = f; ti.uId = 1; ti.lpszText = const_cast<LPWSTR>(g_suggTesto.c_str());
    SendMessageW(g_sugg, TTM_SETMAXTIPWIDTH, 0, MulDiv(300, g_dpi, 96));
    SendMessageW(g_sugg, TTM_UPDATETIPTEXTW, 0, LPARAM(&ti));
    POINT c;
    GetCursorPos(&c);
    SendMessageW(g_sugg, TTM_TRACKPOSITION, 0, MAKELPARAM(c.x + MulDiv(12, g_dpi, 96), c.y + MulDiv(20, g_dpi, 96)));
    SendMessageW(g_sugg, TTM_TRACKACTIVATE, TRUE, LPARAM(&ti));
}

void cambiaVista();
void comando(HWND f, int id) {
    switch (id) {
    case cRec: premiRec(); break;
    case cReplay: premiReplay(); break;
    case cLento: premiRallenty(); break;
    case cLive: premiVai(f); break;
    case cVista: g_pan.imp.mostraUscita = !g_pan.imp.mostraUscita; applica(); break;
    case cPannello: pannelloSiNo(); break;
    case cRegia: cambiaVista(); break;
    default: break;
    }
    aggiornaComandi();
}

// --- vista Regia (regia.cpp): striscia del replay e tasti grandi

regia::Posti postiRegia() {
    const int pw = larghezzaLato(g_w, g_dpi);
    return regia::disponi(g_w - pw, g_h, g_dpi);
}

/// Ridisegna la striscia del replay (10 volte al secondo mentre si vede la Regia, e a ogni clic).
void aggiornaStriscia() {
    if (!g_regiaSu || g_w < 1 || g_h < 1) return;
    const regia::Posti p = postiRegia();
    regia::Striscia &s = g_striscia;
    const Impostazioni &i = g_pan.imp;
    s.durata = i.replay ? g_regU.stato().replay : 0;
    s.attivo = g_rallenty.attivo();
    s.vista = i.replaySec;
    if (!s.inMano()) s.lungo = i.slowmoSec;
    if (!s.attivo && !s.inMano() && !s.sceltaManuale && g_ripartiFa < 0) s.scelto = s.lungo;   // il pezzo giallo torna alla fine, se non spostato a mano
    const int fps = g_regU.fpsReplay();
    s.fattori = fps >= 90 ? std::vector<double>{ 2, 4 } : std::vector<double>{ 2 };
    s.fattore = Rallenty::fattore(fps, i.slowmo4x);
    Cartello c = s.disegna(p.striscia.right - p.striscia.left, p.striscia.bottom - p.striscia.top, g_dpi, g_miniature.elenco(), adesso());
    {
        std::lock_guard<std::mutex> l(g_mPan);
        g_cartStriscia = std::move(c);
        g_strisciaNuova = true;
    }
    SetEvent(g_sveglia);
}

/// Cosa fare dopo un gesto sulla striscia.
void esitoStriscia(int e) {
    using S = regia::Striscia;
    regia::Striscia &s = g_striscia;
    Impostazioni &i = g_pan.imp;
    if (e & S::zoom) i.replaySec = int(s.vista);
    if (e & S::sceltoFattore) i.slowmo4x = s.fattore >= 4;
    if (e & S::sceltaDurata) i.slowmoSec = s.lungo;
    if (e & (S::zoom | S::sceltoFattore | S::sceltaDurata)) applica();
    if (e & S::slowmo) rallentaDa(s.scelto);
    if (e & S::clip) salvaClip();
    if (e) { aggiornaStriscia(); aggiornaComandi(); }
}

/// Tasto W: da OSD a Regia e ritorno (solo se sono accese tutte e due).
void cambiaVista() {
    Impostazioni &i = g_pan.imp;
    if (i.finestra != 0) {
        avviso(i.finestra == 1 ? L"Regia is off: Settings \u203A Output \u203A Window" : L"OSD is off: Settings \u203A Output \u203A Window");
        return;
    }
    i.regia = !i.regia;
    applica();
    if (!i.regia) mostraComandi();
}

/// Tasto grande della Regia sotto il punto (0 REC … 3 LIVE), -1 se nessuno.
int tastoRegia(const regia::Posti &q, POINT p) {
    for (int i = 0; i < 4; i++) if (PtInRect(&q.tasti[i], p)) return i;
    return -1;
}
void premiTastoRegia(HWND f, int i) {
    switch (i) {
    case 0: premiRec(); break;
    case 1: if (g_pan.imp.replay) premiReplay(); break;
    case 2: if (g_pan.imp.replay || g_rallenty.attivo()) premiRallenty(); break;
    case 3: premiVai(f); break;
    default: return;
    }
    aggiornaComandi();
}

LRESULT CALLBACK messaggi(HWND f, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE:
        g_w = LOWORD(l); g_h = HIWORD(l);
        aggiornaPannello();
        SetEvent(g_sveglia);
        return 0;
    case WM_TIMER: {
        if (w == kSuggerimento) { mostraSuggerimento(f); return 0; }
        if (w == kProvaFormati) { g_pan.imp.formato = (g_pan.imp.formato + 1) % 4; applica(); return 0; }
        if (w == kManca) {                           // il pannello mostra solo quello che manca adesso
            // Auto (USB), come il Mac: segue i goggles sul cavo, ma non cambia sorgente a metà di una registrazione o
            // di una diretta
            if (g_rx && !g_tapProva) {
                autoAttiva(g_pan.imp.autoUsb);
                g_rx->soloCavo = g_pan.imp.autoUsb;
                const bool video = g_rx->statistiche().stato == Stato::video;
                autoTapVideo(video && g_rx->imtapAcceso());
                const bool registra = g_regU.vuoleRegistrare() || g_regO.vuoleRegistrare() || g_regN.vuoleRegistrare() || g_regF.vuoleRegistrare();
                if (const int sc = autoScelta(); g_pan.imp.autoUsb && sc >= 0 && !(video && (g_diretta.attiva() || registra))) {
                    Impostazioni n = g_pan.imp;
                    n.applicaAuto(sc);
                    if (n.imtap != g_pan.imp.imtap || n.integra != g_pan.imp.integra) {
                        g_pan.imp = n;
                        integraScollega(false);
                        applica();
                        aggiornaComandi();
                    }
                }
                static int sceltaMenu = -2;
                if (const int sm = autoScelta(); sm != sceltaMenu) { sceltaMenu = sm; aggiornaMenu(); }
            }
            static int prima = 0, listaPrima = 0;
            int lista = 0;
            for (int i = 0; i < 4; i++) lista = lista * 3 + integraControllo(i);
            lista = lista * 4 + scaricoAdb();
            // IM-TAP parte da solo, come sul Mac (Ivan, 25 dic 2026: niente spunta): con G3 / N3 · IM-TAP e con Auto, quando
            // i G3 o gli N3 sono sul cavo e IM-TAP è installato sul PC; si ferma cambiando sorgente o con l'Integra sul cavo
            tapG3(!g_pan.imp.integra && (g_pan.imp.imtap || g_pan.imp.autoUsb));
            lista = lista * 8 + tapG3Stato();
            if (lista != listaPrima) { listaPrima = lista; aggiornaPannello(); }
            if (const int m2 = integraManca(); m2 != prima) {
                prima = m2;
                // manca adb: i due tasti stanno nella scheda Source, quindi si apre da sola
                if (m2 == 1) { g_pan.imp.scheda = 0; if (!g_barra) pannelloSiNo(); }
                aggiornaPannello();
            }
            return 0;
        }
        if (w == kStriscia) { if (g_regiaSu) aggiornaStriscia(); return 0; }
        if (w == kRiparti) {                         // slow-mo fermato da un clic sulla striscia: riparte da lì
            KillTimer(f, kRiparti);
            const double fa = g_ripartiFa;
            g_ripartiFa = -1;
            if (fa >= 0) { g_striscia.scelto = fa; rallentaDa(fa); aggiornaComandi(); }
            return 0;
        }
        aggiornaMenu();                              // G3 o N3 sul cavo: il nome in alto (si rifà solo se cambia)
        // tempo della registrazione sul pulsante; impostazioni salvate se cambiate
        const Registratore::Stato ru = g_regU.stato(), ro = g_regO.stato();
        const bool rec = g_regU.vuoleRegistrare() || g_regO.vuoleRegistrare() || g_regN.vuoleRegistrare() || g_regF.vuoleRegistrare();
        const int sec = rec ? int(std::max({ ru.secondi, ro.secondi, g_regF.reg.stato().secondi, g_regN.secondi() })) : -1;
        // IM-TAP: niente ricollegamenti per avere un fotogramma chiave: arrivano da soli (H.264 e H.265).
        bool ridisegna = statoDiretta() || aggiornaTelefoni();
        if (g_pan.rallentando != g_rallenty.attivo()) { g_pan.rallentando = g_rallenty.attivo(); ridisegna = true; }
        if (sec != g_recMostrato) {
            g_recMostrato = sec;
            g_pan.registrando = rec;
            g_pan.secondi = std::max(sec, 0);
            ridisegna = true;
        }
        if (ridisegna) aggiornaPannello();
        aggiornaComandi();
        {   // col mouse sopra la barra comandi la barra resta
            POINT c;
            const RECT rb = rettBarra();
            if (GetForegroundWindow() == f && GetCursorPos(&c) && ScreenToClient(f, &c) && PtInRect(&rb, c) && barraVisibile()) mostraComandi();
        }
        if (g_daSalvare) { if (g_prova == 0) g_pan.imp.salva(); g_daSalvare = false; }   // le prove non cambiano le tue scelte
        return 0;
    }
    case WM_MOUSELEAVE:
        if (g_pan.passa(-1, -1)) aggiornaPannello();
        g_suggTesto.clear();
        nascondiSuggerimento(f);
        g_ultimoMouse = { -1, -1 };
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MOUSEMOVE: case WM_MOUSEWHEEL: {
        POINT p = { short(LOWORD(l)), short(HIWORD(l)) };
        if (m == WM_MOUSEWHEEL) ScreenToClient(f, &p);
        const int pw = larghezzaLato(g_w, g_dpi);
        const int x0 = g_w - pw;
        if (m == WM_MOUSEMOVE && (p.x != g_ultimoMouse.x || p.y != g_ultimoMouse.y)) {   // Windows ne manda anche da fermo
            if (g_ultimoMouse.x < 0) { TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, f, 0 }; TrackMouseEvent(&t); }
            g_ultimoMouse = p;
            if (g_pan.passa(p.x - x0, p.y)) aggiornaPannello();
            if (p.x < x0) mostraComandi();
            suggerisci(f, p);
        }
        if (m == WM_LBUTTONUP && !g_strisciaPresa) g_pan.mouse(f, WM_LBUTTONUP, p.x - x0, p.y, 0);   // il cursore preso si lascia sempre
        if (g_strisciaPresa) {                       // trascinamento sulla striscia della Regia
            const regia::Posti q = postiRegia();
            const int sx = p.x - q.striscia.left, sy = p.y - q.striscia.top;
            if (m == WM_MOUSEMOVE) esitoStriscia(g_striscia.trascina(sx, sy, adesso()));
            if (m == WM_LBUTTONUP) { g_strisciaPresa = false; ReleaseCapture(); esitoStriscia(g_striscia.su(sx, sy, adesso())); }
            return 0;
        }
        if (g_regiaSu && p.x < x0) {                 // Regia: striscia e tasti grandi
            const regia::Posti q = postiRegia();
            if (m == WM_LBUTTONDOWN) {
                g_suggTesto.clear();
                nascondiSuggerimento(f);
                if (PtInRect(&q.striscia, p)) {
                    const int e = g_striscia.giu(p.x - q.striscia.left, p.y - q.striscia.top, adesso());
                    if (g_striscia.inMano()) { g_strisciaPresa = true; SetCapture(f); }
                    esitoStriscia(e);
                } else premiTastoRegia(f, tastoRegia(q, p));
            }
            if (m == WM_MOUSEWHEEL && PtInRect(&q.striscia, p)) esitoStriscia(g_striscia.rotella(GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA));
            return 0;
        }
        if (m == WM_LBUTTONDOWN) {
            g_suggTesto.clear();
            nascondiSuggerimento(f);
            const RECT rb = rettBarra();
            if (barraVisibile() && PtInRect(&rb, p)) {               // pulsanti della barra comandi
                for (const auto &z : g_barraFatta.zone)
                    if (p.x >= rb.left + z.r.left && p.x < rb.left + z.r.right) {
                        for (const osd::Voce &v : g_voci) if (v.id == z.id && v.abilitato) comando(f, z.id);
                        break;
                    }
                mostraComandi();
                return 0;
            }
        }
        if (pw == 0 || (p.x < x0 && GetCapture() != f && m != WM_LBUTTONUP)) break;
        const int a = g_pan.mouse(f, m, p.x - x0, p.y, m == WM_MOUSEWHEEL ? GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA : 0);
        if (a & Pannello::cambiate) { applica(); aggiornaComandi(); }
        else if (a & Pannello::ridisegna) aggiornaPannello();
        if (a & Pannello::apriChiudi) pannelloSiNo();
        if (a & Pannello::telefoni) { if (g_tel.acceso()) g_tel.spegni(); else g_tel.accendi(); aggiornaTelefoni(); aggiornaPannello(); }
        if (a & Pannello::rec) premiRec();
        if (a & Pannello::replay) premiReplay();
        if (a & Pannello::intero) schermoIntero(f);
        if (a & Pannello::cartella) {                // Videos › IM-LINK Win in Esplora file
            const std::string c = nomeFileVideo("x");
            if (!c.empty()) {
                const int n = MultiByteToWideChar(CP_UTF8, 0, c.c_str(), -1, nullptr, 0);
                std::wstring w(size_t(std::max(n, 1)), L'\0');
                MultiByteToWideChar(CP_UTF8, 0, c.c_str(), -1, w.data(), n);
                w.resize(w.find_last_of(L'\\'));
                ShellExecuteW(f, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        }
        if (a & Pannello::vai) premiVai(f);
        if (a & Pannello::chiave) finestraChiave(f);
        if (a & Pannello::rallenty) premiRallenty();
        return 0;
    }
    case WM_PAINT:
        ValidateRect(f, nullptr);
        SetEvent(g_sveglia);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CAPTURECHANGED:                             // mouse tolto alla finestra: niente resta "preso" (blocco visto da Ivan il 25 dic)
        if (HWND(l) != f) { g_pan.lasciaMouse(); g_strisciaPresa = false; }
        break;
    case WM_RBUTTONDOWN:                                // Regia: clic destro su un segnalino della striscia lo toglie
        if (g_regiaSu) {
            const regia::Posti q = postiRegia();
            const POINT p = { short(LOWORD(l)), short(HIWORD(l)) };
            if (PtInRect(&q.striscia, p)) esitoStriscia(g_striscia.destro(p.x - q.striscia.left, p.y - q.striscia.top, adesso()));
            return 0;
        }
        break;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {                    // manina sui comandi del pannello e sulle icone: si vede cosa si può cliccare
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(f, &p);
            const int x0 = g_w - larghezzaLato(g_w, g_dpi);
            if (p.x >= x0 && g_pan.cliccabile(p.x - x0, p.y)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
        }
        if (g_regiaSu && LOWORD(l) == HTCLIENT) {        // Regia: ↔ sul bordo del riquadro giallo, manina sui tasti
            POINT c;
            const regia::Posti q = postiRegia();
            if (GetCursorPos(&c) && ScreenToClient(f, &c)) {
                const int sx = c.x - q.striscia.left, sy = c.y - q.striscia.top;
                if (PtInRect(&q.striscia, c) && g_striscia.maniglia(sx, sy)) { SetCursor(LoadCursorW(nullptr, IDC_SIZEWE)); return TRUE; }
                if ((PtInRect(&q.striscia, c) && g_striscia.tastino(sx, sy)) || tastoRegia(q, c) >= 0) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        }
        // a schermo intero il cursore sparisce insieme alla barra comandi (sul video, non sul pannello)
        if (g_intero && LOWORD(l) == HTCLIENT && !barraVisibile()) {
            POINT c;
            const int pw = larghezzaLato(g_w, g_dpi);
            if (GetCursorPos(&c) && ScreenToClient(f, &c) && c.x < g_w - pw) { SetCursor(nullptr); return TRUE; }
        }
        break;
    case WM_LBUTTONDBLCLK: {
        const int pw = larghezzaLato(g_w, g_dpi);
        const RECT rb = rettBarra();
        const POINT q = { short(LOWORD(l)), short(HIWORD(l)) };
        if (barraVisibile() && PtInRect(&rb, q)) return 0;      // doppio clic su un pulsante: niente schermo intero
        if (g_regiaSu && q.x < g_w - pw) {                     // Regia: sulla striscia e sui tasti conta come clic
            const regia::Posti pr = postiRegia();
            if (PtInRect(&pr.striscia, q) || tastoRegia(pr, q) >= 0) return messaggi(f, WM_LBUTTONDOWN, w, l);
        }
        if (short(LOWORD(l)) < g_w - pw) schermoIntero(f);     // doppio clic sul video, non sul pannello
        else if (g_pan.mouse(f, m, short(LOWORD(l)) - (g_w - pw), short(HIWORD(l))) & Pannello::cambiate) applica();
        return 0;
    }
    case WM_KEYDOWN:
        if (l & (1 << 30)) return 0;                    // tasto tenuto premuto
        if (w == 'F' || w == VK_F11 || (w == VK_ESCAPE && g_intero)) schermoIntero(f);
        if (w == 'M') premiRallenty();
        if (w == VK_TAB || w == 'D') pannelloSiNo();              // D: vecchio tasto del pannello, resta
        if (w == 'O') { g_pan.imp.osd = !g_pan.imp.osd; applica(); }
        if (w == 'L') premiVai(f);
        if (w == 'U') { g_pan.imp.mostraUscita = !g_pan.imp.mostraUscita; applica(); }
        if (w == 'R') premiRec();
        if (w == 'S') { if (GetKeyState(VK_SHIFT) < 0) salvaClip(); else premiReplay(); }
        if (w == 'W') cambiaVista();
        if (w == 'B') segnaMomento();
        aggiornaComandi();
        if (w == 'C') { int due = 2; g_permesso.compare_exchange_strong(due, 0); SetEvent(g_sveglia); }
        return 0;
    case WM_MEASUREITEM: if (misuraMenu(reinterpret_cast<MEASUREITEMSTRUCT *>(l))) return TRUE; break;
    case WM_DRAWITEM: if (disegnaMenu(reinterpret_cast<const DRAWITEMSTRUCT *>(l))) return TRUE; break;
    case WM_COMMAND: {
        const UINT id = LOWORD(w);
        if (l == 0 && id == kMenuSupporto) ShellExecuteW(f, L"open", L"https://buymeacoffee.com/imfpv", nullptr, nullptr, SW_SHOWNORMAL);
        if (l == 0 && id == kMenuScollega) integraScollega(!integraScollegata());
        else if (l == 0 && id >= kMenuSorgente && id < kMenuSorgente + g_pan.sorgenti().size()) g_pan.scegliSorgente(f, int(id - kMenuSorgente));
        else break;
        applica();
        aggiornaComandi();
        return 0;
    }
    case WM_DPICHANGED: {
        g_dpi = LOWORD(w);
        aggiornaPannello();
        aggiornaComandi();
        const RECT *r = reinterpret_cast<const RECT *>(l);
        if (!g_intero) SetWindowPos(f, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                                    SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case kErrore: {
        wchar_t t[128];
        wsprintfW(t, L"Direct3D 11 is not available on this PC (error 0x%08lX).", static_cast<unsigned long>(w));
        MessageBoxW(f, t, kTitolo, MB_OK | MB_ICONERROR);
        DestroyWindow(f);
        return 0;
    }
    case kImpostaCavo:
        impostaCavo(f, static_cast<unsigned long>(w));
        return 0;
    case kEsternoLibero:                                // il disegno non la usa più: si può chiudere
        if (HWND e = reinterpret_cast<HWND>(w); e && e != g_esterno.load()) {
            DestroyWindow(e);
            if (e == g_estFinestra) g_estFinestra = nullptr;
        }
        return 0;
    case WM_DISPLAYCHANGE:                              // schermo collegato o staccato
        aggiornaEsterno();
        break;
    case WM_EXITSIZEMOVE:                               // la finestra può essere passata su un altro schermo
        aggiornaEsterno();
        return 0;
    case kDirettaFallita: {
        std::unique_ptr<std::wstring> t(reinterpret_cast<std::wstring *>(l));
        statoDiretta();
        aggiornaPannello();
        MessageBoxW(f, (L"The live stream could not start: " + *t + L".").c_str(), kTitolo, MB_OK | MB_ICONWARNING);
        return 0;
    }
    case WM_DEVICECHANGE:                               // dispositivi collegati o staccati (microfoni…)
        g_pan.microfoni = Audio::microfoni();
        aggiornaPannello();
        break;
    case kTelefoniCambiati:                             // un telefono è arrivato o se n'è andato
        if (aggiornaTelefoni()) aggiornaPannello();
        return 0;
    case WM_APP + 9:                                    // --prova-diretta: si parte subito
        premiVai(f);
        return 0;
    case kFineProva:
        DestroyWindow(f);
        return 0;
    case WM_CLOSE:
        // Prima si ferma il disegno, poi si chiude la finestra (vedi wWinMain).
        g_fine = true;
        SetEvent(g_sveglia);
        PostQuitMessage(0);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(f, m, w, l);
}

/// Windows non deve mettere l'app a bassa priorità (EcoQoS) né rallentarle l'orologio.
void pienaVelocita() {
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE p = {};
    p.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    p.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p);
#ifdef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
    p.ControlMask |= PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;   // solo Windows 11
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p);
#endif
    timeBeginPeriod(1);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE app, HINSTANCE, PWSTR, int mostra) {
    std::string ip = "192.168.2.1";
    int porta = 9003, na = 0;
    bool fisso = false;
    if (LPWSTR *a = CommandLineToArgvW(GetCommandLineW(), &na)) {
        for (int i = 1; i < na; i++) {
            const std::wstring x = a[i];
            if (x == L"--goggles" && i + 1 < na) {
                fisso = true;
                const std::wstring v = a[++i];
                const size_t d = v.find(L':');
                ip.assign(v.begin(), d == std::wstring::npos ? v.end() : v.begin() + ptrdiff_t(d));
                if (d != std::wstring::npos) porta = _wtoi(v.c_str() + d + 1);
            } else if (x == L"--prova-diretta" && i + 1 < na) {
                g_provaDiretta = utf8(a[++i]);
            } else if (x == L"--imtap" && i + 1 < na) {
                g_tapProva = true;
                g_tapIndirizzo = utf8(a[++i]);
            } else if (x == L"--integra") {             // solo prove: sorgente Integra
                g_tapProva = true;
                g_tapIndirizzo = Ricevitore::kIntegra;
            } else if (x == L"--prova-mic") {
                g_diretta.audio.provaMic = true;
            } else if (x == L"--prova-scorri" && i + 1 < na) {   // solo prove: pannello già scorso
                g_pan.provaScorri = _wtoi(a[++i]);
            } else if (x == L"--pannello") {            // solo prove: pannello aperto, su una sezione (0-6)
                g_provaPannello = true;
                if (i + 1 < na && a[i + 1][0] >= L'0' && a[i + 1][0] <= L'6') g_pan.imp.scheda = _wtoi(a[++i]);
            } else if (x == L"--prova-luce" && i + 1 < na) {
                g_provaLuce = _wtoi(a[++i]);
            } else if (x == L"--prova-modello" && i + 1 < na) {
                g_provaModello = a[++i];
            } else if (x == L"--condividi") {           // solo prove: condivisione ai telefoni accesa all'avvio
                g_provaCondividi = true;
            } else if (x == L"--prova-formati") {
                g_provaFormati = true;
            } else if (x == L"--regia") {               // solo prove: si parte nella vista Regia
                g_provaRegia = true;
            } else if (x == L"--prova-apertura") {
                g_provaApertura = true;
            } else if (x == L"--hdmi-prova") {
                g_hdmiProva = true;
            } else if (x == L"--prova" && i + 2 < na) {
                g_prova = _wtof(a[i + 1]);
                g_provaFile = a[i + 2];
                i += 2;
            }
        }
        LocalFree(a);
    }
    pienaVelocita();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // finestre "Apri file"
    attesa::avvia();                                     // GDI+ per la schermata d'attesa
    {
        const int scheda = g_pan.imp.scheda;
        g_pan.imp = Impostazioni::carica();
        if (g_tapProva && g_tapIndirizzo == Ricevitore::kIntegra) { g_pan.imp.imtap = g_pan.imp.integra = true; g_tapProva = false; }   // solo prove
        if (g_provaPannello) g_pan.imp.scheda = scheda;
        if (g_tapProva) g_pan.imp.autoUsb = false;                 // solo prove: la sorgente la dà la riga di comando
        if (g_pan.imp.autoUsb) g_pan.imp.applicaAuto(-1);         // Auto: si parte dalla liveview sul cavo, poi decide lui
    }
    // all'avvio il pannello è come l'ultima volta (la prima volta chiuso); le prove partono sempre uguali
    g_barra = g_prova > 0 ? g_provaPannello : g_pan.imp.pannello;
    if (g_prova > 0) { g_pan.imp.osd = true; g_pan.imp.finestra = 0; g_pan.imp.regia = g_provaRegia; }
    else if (g_provaRegia) { g_pan.imp.regia = true; if (g_pan.imp.finestra == 1) g_pan.imp.finestra = 0; }
    g_striscia.vista = g_pan.imp.replaySec;
    g_striscia.lungo = g_striscia.scelto = g_pan.imp.slowmoSec;
    g_imp = g_pan.imp;
    g_regU.replay(g_pan.imp.replay);
    g_sveglia = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_immagine = av_frame_alloc();
    g_rivedi = av_frame_alloc();

    WNDCLASSEXW c = { sizeof c };
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = messaggi;
    c.hInstance = app;
    c.hIcon = c.hIconSm = LoadIconW(app, MAKEINTRESOURCEW(1));
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.lpszClassName = L"IMLINKWin";
    if (!RegisterClassExW(&c)) return 1;
    WNDCLASSEXW ck = { sizeof ck };
    ck.lpfnWndProc = messaggiChiave;
    ck.hInstance = app;
    ck.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    ck.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    ck.lpszClassName = L"IMLINKChiave";
    RegisterClassExW(&ck);
    WNDCLASSEXW ce = { sizeof ce };
    ce.lpfnWndProc = messaggiEsterno;
    ce.hInstance = app;
    ce.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    ce.lpszClassName = L"IMLINKEsterno";
    RegisterClassExW(&ce);

    // video 960x720 punti (4:3), più il pannello a destra se è aperto, ingranditi secondo la scala dello schermo.
    const UINT dpi = GetDpiForSystem();
    RECT r = { 0, 0, MulDiv(960 + (g_barra ? 280 : 0), dpi, 96), MulDiv(720, dpi, 96) };
    HMENU menu = nullptr;
    g_dpi = int(dpi);
    aggiornaMenu();
    menu = g_menu;
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, menu != nullptr, 0, dpi);
    g_finestra = CreateWindowExW(0, c.lpszClassName, kTitolo, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                 r.right - r.left, r.bottom - r.top, nullptr, menu, app, nullptr);
    if (!g_finestra) return 1;
    g_dpi = int(GetDpiForWindow(g_finestra));
    g_tel.cambiato = [] { PostMessageW(g_finestra, kTelefoniCambiati, 0, 0); };
    if (g_provaCondividi) { g_tel.accendi(); aggiornaTelefoni(); }
    if (g_provaFormati) SetTimer(g_finestra, kProvaFormati, 700, nullptr);
    SetTimer(g_finestra, kManca, 300, nullptr);
    {   // suggerimenti col mouse fermo (al posto delle righe grigie di spiegazione, come il Mac)
        INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_WIN95_CLASSES };
        InitCommonControlsEx(&ic);
        g_sugg = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                 0, 0, 0, 0, g_finestra, nullptr, app, nullptr);
        TOOLINFOW ti = { sizeof ti };
        ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
        ti.hwnd = g_finestra; ti.uId = 1; ti.lpszText = const_cast<LPWSTR>(L"");
        if (g_sugg) SendMessageW(g_sugg, TTM_ADDTOOLW, 0, LPARAM(&ti));
    }
    aggiornaComandi();
    mostraComandi();
    // Su uno schermo piccolo o molto ingrandito la finestra uscirebbe dal bordo, nascondendo la barra in basso.
    MONITORINFO mi = { sizeof mi };
    RECT wr;
    if (GetMonitorInfoW(MonitorFromWindow(g_finestra, MONITOR_DEFAULTTONEAREST), &mi) && GetWindowRect(g_finestra, &wr)) {
        const RECT &a = mi.rcWork;
        const int w = std::min(wr.right - wr.left, a.right - a.left), h = std::min(wr.bottom - wr.top, a.bottom - a.top);
        SetWindowPos(g_finestra, nullptr, std::clamp(wr.left, a.left, a.right - w), std::clamp(wr.top, a.top, a.bottom - h),
                     w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(g_finestra, mostra);

    static Decoder decoder;
    if (!decoder.apri()) {
        MessageBoxW(g_finestra, L"The H.264 decoder could not start.", kTitolo, MB_OK | MB_ICONERROR);
        return 1;
    }
    static double arrivo;                                // solo thread di decodifica
    decoder.immagine = [](const AVFrame *f) {
        if (g_rx) g_rx->ultimaImmagine = adesso();
        if (g_rx) g_rx->immagini++;
        if (g_nascondiFino.load() > adesso()) return;    // immagine grigia del tap e quelle costruite sopra
        if (g_rx && g_rx->nascondiFino.load() > adesso()) return;   // Integra: immagine che si ricostruisce a strisce
        // IM-TAP: dopo un collegamento o un salto si mostra solo dal primo IRAP (max 2 s): niente blocchi.
        if (g_tapAspettaIrap.load() > 0) {
            if (f->flags & AV_FRAME_FLAG_KEY) g_tapAspettaIrap = 0;
            else if (adesso() < g_tapAspettaIrap.load()) return;
            else g_tapAspettaIrap = 0;
        }
        g_decodificate++;
        g_regO.immagine(f, arrivo);                      // solo se si registra l'originale
        {
            std::lock_guard<std::mutex> l(g_mImmagine);
            av_frame_unref(g_immagine);                  // se lo schermo è indietro si tiene solo l'ultima
            if (av_frame_ref(g_immagine, f) < 0) return;
            g_arrivo = arrivo;
        }
        SetEvent(g_sveglia);
    };
    decoder.pacchetto = [](const uint8_t *p, int n, bool hevc) {
        if (g_regN.pacchetto(p, n, hevc, decoder.larghezza(), decoder.altezza(), arrivo)) g_nascondiFino = 0;
    };
    static Ricevitore rx(ip, uint16_t(porta), fisso);
    g_rx = &rx;
    if (g_tapProva) rx.imtap(true, g_tapIndirizzo);
    else if (g_pan.imp.imtap) { g_tapIndirizzo = indirizzoFlusso(g_pan.imp); rx.imtap(true, g_tapIndirizzo); }
    Registratore::bitrate = rx.imtapAcceso() ? 50000000 : 20000000;
    rx.consuma = [](const Ricevitore::Dati &d, bool salto, double t) {
        arrivo = t;
        decoder.modo(g_rx->modoDecoder());               // liveview DJI H.264, IM-TAP H.264 o H.265
        if (salto) {
            decoder.riparti();
            if (decoder.modoAttuale() != 0) g_tapAspettaIrap = adesso() + 2;   // IM-TAP, H.264 o H.265
        }
        const uint64_t prima = g_decodificate;
        const double t0 = adesso();
        decoder.dai(d.data(), d.size());
        if (g_prova > 0 && g_decodificate != prima) {
            std::lock_guard<std::mutex> l(g_misure.m);
            g_misure.decodifica.push_back(adesso() - t0);
        }
    };
    g_regU.parti();
    g_regO.parti();
    g_regN.parti();
    g_regF.parti();
    avformat_network_init();
    g_pan.microfoni = Audio::microfoni();
    g_diretta.avviso = [](const std::wstring &t) { avviso(t); };
    g_diretta.fallita = [](const std::wstring &t) { PostMessageW(g_finestra, kDirettaFallita, 0, LPARAM(new std::wstring(t))); };
    if (!g_provaDiretta.empty()) PostMessageW(g_finestra, WM_APP + 9, 0, 0);
    SetTimer(g_finestra, kOrologio, 250, nullptr);
    SetTimer(g_finestra, kStriscia, 100, nullptr);
    rx.parti();
    std::thread td(disegno, &rx);
    aggiornaEsterno();                                   // secondo schermo scelto l'ultima volta, se collegato

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    g_fine = true;
    SetEvent(g_sveglia);
    g_rallenty.ferma();
    td.join();
    g_regU.chiudi();                                     // la registrazione in corso si chiude bene
    g_regO.chiudi();
    g_regN.chiudi();
    g_regF.chiudi();
    g_diretta.chiudi();                                  // chiude bene il collegamento
    if (g_daSalvare && g_prova == 0) g_pan.imp.salva();
    spegniIntegraAllUscita();                            // ExitProcess salta atexit
    tapG3(false);                                        // prima di adb, se no lo riaccende
    spegniAdb();                                         // per ultimo: se resta acceso tiene occupata la cartella
    ExitProcess(0);                                      // chiude anche ricezione e decodifica
}
