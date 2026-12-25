// Condivisione ai telefoni, come mac/app/Condivisione.swift: il video d'uscita (lo stesso di OBS e della diretta) va ai
// telefoni sulla stessa rete Wi-Fi del PC. Il telefono inquadra il QR nel pannello e lo vede nel browser, senza app.
// Formato MJPEG (una JPEG dopo l'altra in una sola risposta HTTP): lo apre qualunque browser, anche da http:// senza
// certificato, e non accumula ritardo. Una codifica sola per tutti; a chi resta indietro si saltano i fotogrammi.
// Spenta di default, non si accende da sola. Porte 8080–8089.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
struct AVFrame;

class Telefoni {
public:
    ~Telefoni() { spegni(); }
    void accendi();
    void spegni();
    bool acceso() const { return acceso_; }
    /// Qualcuno sta guardando: serve calcolare l'uscita.
    bool guarda() const { return acceso_ && clienti_ > 0; }
    int quanti() const { return clienti_; }
    /// "http://IP:porta" del PC sulla rete locale, vuoto se spenta o senza rete.
    std::string indirizzo() const;
    std::string errore() const { std::lock_guard<std::mutex> l(m_); return errore_; }
    /// Immagine d'uscita NV12 (thread del disegno): se ne tiene un riferimento, la codifica è in un altro thread.
    void aggiungi(const AVFrame *f);
    /// Qualcosa da mostrare nel pannello è cambiato (da un thread qualsiasi).
    std::function<void()> cambiato = [] {};

private:
    void ascolta(uintptr_t s);
    void servi(uintptr_t c);
    void codifica();

    std::atomic<bool> acceso_{ false };
    std::atomic<int> clienti_{ 0 }, porta_{ 0 };
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::string errore_;
    uintptr_t ascolto_ = ~uintptr_t(0);
    std::vector<uintptr_t> aperti_;          // socket dei telefoni, per chiuderli allo spegnimento
    AVFrame *daFare_ = nullptr;              // ultima immagine da codificare
    std::vector<uint8_t> jpeg_;              // ultima JPEG pronta
    uint64_t numero_ = 0;                    // cresce a ogni JPEG nuova
    double ultima_ = 0;
    int vivi_ = 0;                           // thread ancora in giro (si aspetta che finiscano allo spegnimento)
};
