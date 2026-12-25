// Rivedere gli ultimi secondi dalla memoria del replay (pacchetti già compressi), come IM-LINK Mac:
// - Rallenty (tasto M, Rallenty.swift): gli ultimi secondi (2–30, scelti sulla striscia della Regia) più lenti,
//   o un tratto scelto sulla striscia; 2× a 50/60 fps, a 100 fps 2× o 4× (scelta sulla striscia);
// Le immagini (YUV 4:2:0, misura dell'uscita) vanno a schermo, HDMI, OBS, diretta e registrazione dell'uscita;
// il dal vivo intanto continua a riempire il replay. Decodifica con libavcodec, in un thread proprio.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "registratore.h"
struct AVFrame;
struct AVCodecContext;
struct AVPacket;

/// Decodificatore dei pacchetti del replay: uno alla volta, in ordine (niente B-frame).
class DecRivedi {
public:
    ~DecRivedi();
    bool apri(const CopiaReplay &c);
    AVFrame *decodifica(const AVPacket *p);      // immagine nuova (da liberare) o nullptr
    void azzera();                               // prima di ripartire da un fotogramma chiave
private:
    AVCodecContext *c_ = nullptr;
};

class Rallenty {
public:
    /// Quante volte più lento (come il Mac, 18 dic 2026): sotto i 90 fps sempre 2×; a 100 fps 4× o 2× (quattro).
    static double fattore(int fps, bool quattro) { return fps >= 90 && quattro ? 4 : 2; }
    std::function<void(const AVFrame *)> mostra;                 // dal thread del rallentatore
    std::function<void(int mostrate, double secondi)> fine;      // dal thread del rallentatore
    bool avvia(std::unique_ptr<CopiaReplay> c, double fattore);  // false: niente da decodificare
    void ferma() { ferma_ = true; }
    bool attivo() const { return attivo_; }
    ~Rallenty();
private:
    std::atomic<bool> attivo_{ false }, ferma_{ false };
    std::thread th_;
};
