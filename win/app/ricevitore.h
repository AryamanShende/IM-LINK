// Ricezione UDP dai Goggles 3 (Share Liveview): copia fedele di mac/app/Ricevitore.swift.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

enum class Stato { senzaRete, attesa, muto, video };
enum class Cavo { nessuno, senzaIndirizzo, pronto };   // goggles collegati col cavo USB-C?

struct Statistiche {
    Stato stato = Stato::senzaRete;
    bool usb = false;                // il video passa dal cavo
    Cavo cavo = Cavo::nessuno;
    unsigned long cavoIndice = 0;    // numero della scheda di rete del cavo, per darle l'indirizzo
    uint64_t byte = 0, persi = 0, ricevuti = 0, salti = 0;   // totali dall'avvio dell'app
    std::string nota;                // spiegazione in più per la schermata d'attesa (vuota = niente)
    bool pronto = false;             // i goggles hanno risposto: si può accendere la O4 (semaforo, come il Mac)
};

/// Goggles DJI sul cavo USB, anche prima che rispondano: somma di kG3, kAltri (0 = nessuno). Controllo in sottofondo ogni 2 s.
constexpr int kG3 = 1, kAltri = 4;
int gogglesSulCavo(bool cerca = true);   // cerca = false: solo l'ultima risposta (l'elenco USB di Windows costa)



class Ricevitore {
public:
    using Dati = std::vector<uint8_t>;
    /// fisso: si parla solo con ip:porta (prove), senza cercare il cavo.
    Ricevitore(std::string ip, uint16_t porta, bool fisso) : ip_(std::move(ip)), porta_(porta), fisso_(fisso) {}
    /// Dati, "c'è stato un salto", ora di arrivo. Chiamata dal thread di decodifica.
    std::function<void(const Dati &, bool, double)> consuma;
    void parti();                 // i thread vivono fino alla chiusura del programma
    Statistiche statistiche() { std::lock_guard<std::mutex> l(lucchetto_); return st_; }
    /// Liveview DJI solo sul cavo, mai sul Wi-Fi (sorgente Auto).
    std::atomic<bool> soloCavo{ false };

private:
    struct Pezzo { Dati dati; bool salto; double arrivo; };
    void ricevi();
    void svuota();
    void metti(Dati d, double t);

    const std::string ip_;
    const uint16_t porta_;
    const bool fisso_;
    std::mutex lucchetto_;
    Statistiche st_;
    std::mutex mcoda_;
    std::condition_variable coda_;
    std::deque<Pezzo> pezzi_;
    size_t arretrato_ = 0;
    std::optional<double> inLavoro_;   // ora di arrivo del pezzo che si sta decodificando
    bool cercaSPS_ = true, salto_ = false;
};
