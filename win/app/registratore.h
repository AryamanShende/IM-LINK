// Registrazione (tasto R) e replay dell'ultimo minuto (tasto S salva gli ultimi 10/20/30/60 s, Shift+S il tratto
// scelto sulla striscia della Regia), come in IM-LINK Mac.
// Uno per file: l'uscita elaborata (con il replay) e, se scelto, l'originale dei goggles.
// Il video dei goggles ha un solo fotogramma chiave all'inizio: una copia presa a metà non si aprirebbe,
// quindi si ricomprime con la scheda video del PC (Media Foundation), un fotogramma chiave al secondo.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
struct AVFrame;
struct AVPacket;
struct AVCodecParameters;

/// Copia dei pacchetti compressi del replay (per rivedere gli ultimi secondi). Libera tutto da sé.
struct CopiaReplay {
    std::vector<AVPacket *> pacchetti;   // dal fotogramma chiave, in ordine (senza riordino: niente B-frame)
    AVCodecParameters *par = nullptr;    // per aprire il decodificatore
    int fps = 0;                         // griglia dei pts (1/fps)
    // tratto voluto (pts): i pacchetti partono dal fotogramma chiave prima di daPts, quelli prima si decodificano
    // ma non si mostrano; dopo aPts non ce ne sono
    int64_t daPts = INT64_MIN, aPts = INT64_MAX;
    CopiaReplay() = default;
    CopiaReplay(const CopiaReplay &) = delete;
    CopiaReplay &operator=(const CopiaReplay &) = delete;
    ~CopiaReplay();
};

class Registratore {
public:
    struct Stato {
        bool registra = false;
        double secondi = 0;              // durata della registrazione in corso
        double replay = 0;               // secondi pronti per il replay
    };
    static constexpr double kMemoria = 60;       // secondi tenuti per il replay (come il Mac dal 18 dic 2026)
    /// prefisso del file ("volo", "originale"); conReplay: tiene l'ultimo minuto (solo l'uscita)
    Registratore(const char *prefisso, bool conReplay) : prefisso_(prefisso), conReplay_(conReplay) {}
    /// bit/s dei file: 20 Mbit/s col liveview DJI (come il Mac). Vale dal prossimo file.
    static inline std::atomic<int64_t> bitrate{ 20000000 };
    /// Registrazione chiusa e salvata (percorso UTF-8), dal thread del registratore.
    std::function<void(const std::string &)> salvato;
    void parti();
    /// Ogni immagine decodificata, anche quando non si registra: così la velocità è già nota quando si preme R.
    static void arrivata(double t);
    /// Un'immagine YUV420P o NV12. Si tiene un riferimento, non si copia. Ignorata se non serve.
    void immagine(const AVFrame *f, double t);
    void registra(bool si, bool parla = true);   // avvia o ferma; parla: dice "Recording saved" ecc.
    bool vuoleRegistrare() const { return vuoleRegistrare_; }
    void replay(bool si) { replayAcceso_ = si && conReplay_; cv_.notify_one(); }
    bool serve() const { return vuoleRegistrare_ || replayAcceso_; }
    /// Salva in un MP4 (senza ricomprimere) gli ultimi `secondi` (prefisso "replay").
    void salvaReplay(double secondi) { salvaTratto(secondi, secondi, "replay"); }
    /// Salva il tratto che inizia `fa` secondi fa e dura `lungo` (Shift+S, prefisso "clip"), dal fotogramma chiave prima.
    void salvaTratto(double fa, double lungo, const char *prefisso);
    /// Gli ultimi `secondi` del replay (copia), dal fotogramma chiave più vicino prima. false se non c'è niente.
    bool ultimi(double secondi, CopiaReplay &c);
    /// Il tratto che inizia `fa` secondi fa e dura `lungo` (copia), con daPts/aPts. false se non c'è niente.
    bool tratto(double fa, double lungo, CopiaReplay &c);
    Stato stato();
    int fpsReplay() { std::lock_guard<std::mutex> l(mr_); return fpsRep_; }   // velocità della sorgente nel replay
    void chiudi();                               // all'uscita: chiude bene il file in corso

private:
    struct Voce { AVFrame *f; double t; };
    void lavora();
    const char *prefisso_;
    const bool conReplay_;
    std::atomic<bool> replayAcceso_{ false }, parla_{ true };

    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Voce> coda_;
    std::mutex mr_;                              // replay_, par_, fpsRep_ (li legge anche ultimi())
    std::deque<AVPacket *> replay_;              // ultimo minuto codificato, dal primo fotogramma chiave
    AVCodecParameters *par_ = nullptr;
    int fpsRep_ = 0;
    std::thread th_;
    std::atomic<bool> vuoleRegistrare_{ false }, fine_{ false };
    Stato st_;
};

/// Percorso nuovo in Video\STX Link (UTF-8), es. "originale_2026-12-13_10-00-00.mp4"; vuoto se manca la cartella.
std::string nomeFileVideo(const char *prefisso);
std::wstring soloNomeFile(const std::string &percorso);
