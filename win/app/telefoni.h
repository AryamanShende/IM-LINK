// Condivisione del video dal vivo su http://127.0.0.1:8080/video, per i programmi su questo PC; se richiesto anche ai
// telefoni sulla stessa rete Wi-Fi (QR nel pannello). Le immagini arrivano dal decodificatore, senza passare dalla
// scheda video: niente attese e funziona anche con la finestra ridotta a icona.
// Formato MJPEG (una JPEG dopo l'altra in una sola risposta HTTP): lo apre qualunque browser, anche da http:// senza
// certificato, e non accumula ritardo. Una codifica sola per tutti; a chi resta indietro si saltano i fotogrammi.
// Si accende all'avvio (Impostazioni::condividi). Porte 8080–8089: chi guarda si aspetta la 8080.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
struct AVFrame;

class Telefoni {
public:
    ~Telefoni() { spegni(); }
    static constexpr int kPorta = 8080;
    /// rete = false: solo questo PC (127.0.0.1). true: anche gli altri dispositivi della rete, senza password.
    void accendi(bool rete);
    void riprova();
    int porta() const { return porta_; }
    /// Medie in secondi: riduzione, codifica JPEG, e dal fotogramma decodificato alla JPEG pronta.
    struct Tempi { int w = 0, h = 0; double scala = 0, codifica = 0, totale = 0, fps = 0; };
    Tempi tempi() const;
    bool misura = false;                             // solo prove: si tengono tutte le misure
    struct Misura { double scala, codifica, totale, byte; };
    std::vector<Misura> prendiMisure() { std::lock_guard<std::mutex> l(m_); return misure; }
    void spegni();
    bool acceso() const { return acceso_; }
    /// Qualcuno sta guardando.
    bool guarda() const { return acceso_ && clienti_ > 0; }
    int quanti() const { return clienti_; }
    /// "http://IP:porta" del PC sulla rete locale, vuoto se spenta o senza rete.
    std::string indirizzo() const;
    std::string errore() const { std::lock_guard<std::mutex> l(m_); return errore_; }
    /// Immagine appena decodificata (thread di decodifica): se ne tiene un riferimento, la codifica è in un altro thread.
    void aggiungi(const AVFrame *f);
    /// Qualcosa da mostrare nel pannello è cambiato (da un thread qualsiasi).
    std::function<void()> cambiato = [] {};

private:
    void ascolta(uintptr_t s);
    void servi(uintptr_t c);
    void codifica();

    std::atomic<bool> acceso_{ false }, rete_{ false };
    std::atomic<int> clienti_{ 0 }, porta_{ 0 };
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::string errore_;
    uintptr_t ascolto_ = ~uintptr_t(0);
    std::vector<uintptr_t> aperti_;          // socket dei telefoni, per chiuderli allo spegnimento
    AVFrame *daFare_ = nullptr;              // ultima immagine da codificare
    std::shared_ptr<const std::vector<uint8_t>> jpeg_;   // ultima JPEG pronta
    std::shared_ptr<const std::vector<uint8_t>> cartello_;   // "Waiting for video", finché non c'è video
    Tempi tempi_;
    std::vector<Misura> misure;
    uint64_t numero_ = 0;                    // cresce a ogni JPEG nuova
    double ultima_ = 0;
    int vivi_ = 0;                           // thread ancora in giro (si aspetta che finiscano allo spegnimento)
};
