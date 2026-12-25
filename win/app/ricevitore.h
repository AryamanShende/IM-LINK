// Ricezione UDP dai Goggles 3 (Share Liveview): copia fedele di mac/app/Ricevitore.swift.
// In più, come IM-LINK Mac 0.10/0.11: sorgente IM-TAP, un flusso H.264 o H.265 Annex-B su TCP
// (porta 5901) dai goggles con IM-TAP. L'app legge e basta: non manda niente ai goggles.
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
    bool imtap = false;              // sorgente IM-TAP attiva
    std::string codec;               // IM-TAP: "H.264" o "H.265" quando arriva il video del drone
    std::string imtapDove;           // IM-TAP: indirizzo collegato, o l'ultimo provato
    std::string nota;                // spiegazione in più per la schermata d'attesa (vuota = niente)
    bool pronto = false;             // i goggles hanno risposto: si può accendere la O4 (semaforo, come il Mac)
};

/// adb.exe se c'è: accanto all'exe, nel PATH o nell'Android SDK. Vuoto se manca.
std::wstring trovaAdb();
/// Goggles N3 sul cavo: stesso ID USB dei G3 (2ca3:0020), li distingue solo il nome USB "Goggles_N3". Il risultato
/// arriva da un controllo in sottofondo ogni 2 s, quindi si può chiamare spesso (anche dal disegno).
bool n3SulCavo();
/// Goggles DJI sul cavo USB, anche prima che rispondano: somma di kG3, kN3, kAltri (0 = nessuno). Stesso controllo in sottofondo.
constexpr int kG3 = 1, kN3 = 2, kAltri = 4;
int gogglesSulCavo();

class AdbIntegra;                    // integra.cpp
/// Lista di controllo del pannello: 0 = adb, 1 = goggles sul cavo, 2 = IM-TAP sui goggles, 3 = driver WinUSB.
/// Ritorna 0 non ancora controllato, 1 c'è (visto davvero), 2 manca.
int integraControllo(int cosa);
int integraManca();                    // cosa manca adesso: 0 niente, 1 adb, 2 driver WinUSB (il pannello mostra solo quello)
std::wstring installaAdb(const std::wstring &file);   // zip di Google o adb.exe scelto dall'utente: "" = fatto, se no l'errore
void scaricaAdb();                       // da Google, in sottofondo, e lo installa: chiamare solo dopo il sì dell'utente
int scaricoAdb();                        // 0 fermo, 1 in corso, 2 Google non raggiungibile, 3 file non valido
std::wstring adbRicordato();          // cartella con la copia di adb che vale per tutte le build
/// Watchdog IM-TAP dei G3 (programma di IM-TAP già installato sul PC): acceso solo con G3 · IM-TAP e se l'utente lo vuole.
/// Si chiama spesso, fa qualcosa solo se cambia. Stato: 0 spento, 1 acceso, 2 non installato, 3 già aperto per conto suo,
/// 4 si è chiuso da solo, 5 manca adb, 6 G3 non sul cavo, 7 c'è l'Integra sul cavo (resta spento).
void tapG3(bool voluto);
int tapG3Stato();
void registroIntegra(const std::string &s);   // riga nel registro integra.log
bool integraScollegata();             // true = l'utente ha premuto "Disconnect goggles"
void integraScollega(bool si);
void spegniIntegraAllUscita();       // toglie il flag del dump dai goggles (chiusura dell'app)
/// Sorgente "Auto (USB)" (come SorgenteAuto.swift del Mac): un thread guarda i goggles sul cavo e sceglie la sorgente.
/// Mai il Wi-Fi. autoScelta(): -1 = ancora niente sul cavo, altrimenti kAutoLiveview / kAutoImtap / kAutoIntegra.
constexpr int kAutoLiveview = 0, kAutoImtap = 1, kAutoIntegra = 2;
void autoAttiva(bool si);
int autoScelta();
void autoTapVideo(bool si);              // il video IM-TAP sta arrivando: inutile interrogare i goggles

/// Da chiamare prima di usare adb: se il suo servizio (porta 5037) non girava già, lo accende IM-LINK e lo spegne all'uscita.
void adbInUso(const std::wstring &adb);
void spegniAdb();                        // da chiamare per ultimo prima di ExitProcess (che salta atexit)
bool adbFinito();                        // true = si sta chiudendo: adb non si lancia più, se no il servizio si riaccende
/// Cartella di partenza per adb: mai quella di IM-LINK, che altrimenti non si può cancellare finché adb gira.
const wchar_t *cartellaNeutra();

class Ricevitore {
public:
    using Dati = std::vector<uint8_t>;
    /// fisso: si parla solo con ip:porta (prove), senza cercare il cavo.
    Ricevitore(std::string ip, uint16_t porta, bool fisso) : ip_(std::move(ip)), porta_(porta), fisso_(fisso) {}
    /// Dati, "c'è stato un salto", ora di arrivo. Chiamata dal thread di decodifica.
    std::function<void(const Dati &, bool, double)> consuma;
    void parti();                 // i thread vivono fino alla chiusura del programma
    /// IM-TAP acceso o spento; indirizzo "HOST:PORTA" oppure "auto" (cavo, Wi-Fi dei goggles, adb).
    void imtap(bool si, const std::string &indirizzo);
    bool imtapAcceso() const { return imtap_; }
    /// Decoder da usare: 0 liveview DJI (H.264, un thread), 1 IM-TAP H.265, 2 IM-TAP H.264.
    int modoDecoder();
    Statistiche statistiche() { std::lock_guard<std::mutex> l(lucchetto_); return st_; }
    /// Ora dell'ultima immagine decodificata (la scrive il decoder): IM-TAP si ricollega se arrivano dati senza immagini.
    std::atomic<double> ultimaImmagine{ 0 };
    /// Liveview DJI solo sul cavo, mai sul Wi-Fi (sorgente Auto).
    std::atomic<bool> soloCavo{ false };
    /// Integra: l'immagine si ricostruisce a strisce (~1,3 s) dopo l'inizio del flusso; fino ad allora non si mostra.
    std::atomic<double> nascondiFino{ 0 };
    std::atomic<uint64_t> immagini{ 0 };      // immagini decodificate, per il registro
    /// Indirizzo interno della sorgente Integra (al posto di HOST:PORTA).
    static constexpr const char *kIntegra = "integra:adb";
    static constexpr const char *kIntegraOff = "integra:off";     // goggles scollegati dal pannello

private:
    struct Pezzo { Dati dati; bool salto; double arrivo; };
    void ricevi();
    void svuota();
    void metti(Dati d, double t);
    void riceviImtap();
    void scollegaIntegra(const std::string &a);
    void riceviIntegra(const std::string &a);                              // integra.cpp
    bool usbVeloceIntegra(const std::string &a, AdbIntegra &adb, bool &dettoDriver);
    bool riceviIntegraUsb(const std::string &a, AdbIntegra &adb, bool &dettoDriver, bool *senzaDriver = nullptr);
    std::vector<uint8_t> codaPrima_;          // ultimi byte del blocco prima (protetto da mcoda_)
    std::atomic<bool> maiSaltare_{ false };   // Integra: niente keyframe nel flusso, i dati in coda non si buttano mai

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
    std::atomic<bool> imtap_{ false }, ricollegaOra_{ false };
    std::string imtapIndirizzo_ = "auto";            // protetto da lucchetto_
    bool codaTap_ = false;                           // protetto da mcoda_: i pezzi in coda vengono da IM-TAP
    bool tapHevc_ = true;                            // protetto da mcoda_: codec del flusso IM-TAP trovato
};
