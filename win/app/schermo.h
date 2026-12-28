// Disegno con Direct3D 11. Si usa da un solo thread (quello del disegno).
// La finestra è fatta di strati: video (grezzo o uscita) e "cartelli" disegnati con GDI (pannello, attesa) o
// trasparenti sopra il video ("veline": OSD e barra comandi, come IM-LINK Mac dal 16 dic 2026).
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <vector>
#include "uscita.h"
struct AVFrame;

/// Immagine BGRA preparata con GDI (scritte, pannello).
struct Cartello { int w = 0, h = 0; std::vector<uint32_t> px; };

struct Strato {
    enum Tipo { grezzo, uscita, cartello, velina, rivisto } tipo;   // velina: cartello trasparente (BGRA premoltiplicato);
                                                                    // rivisto: immagine dello slow-mo (ultimi secondi rivisti)
    int slot;            // per i cartelli
    RECT r;              // dove, in pixel della finestra
    float alfa = 1;      // solo velina: 0 invisibile … 1 piena (barra comandi che sfuma)
    bool operator==(const Strato &o) const { return tipo == o.tipo && slot == o.slot && EqualRect(&r, &o.r) && alfa == o.alfa; }
};

class Schermo {
public:
    static constexpr int kSlot = 6;   // 0 attesa, 1 OSD, 2 pannello, 3 barra comandi, 4 Regia, 5 striscia del replay
    ~Schermo() { chiudi(); }
    HRESULT apri(HWND f);
    void chiudi();
    bool carica(const AVFrame *f);                  // copia l'immagine dei goggles nella scheda video
    bool caricaRivisto(const AVFrame *f);           // immagine rivista (slow-mo): a parte, il dal vivo resta
    /// L'immagine rivista in BGRA (per Spout mentre si rivedono gli ultimi secondi). nullptr se non c'è.
    ID3D11Texture2D *rivistoBGRA();
    void caricaCartello(int slot, const Cartello &c);
    uint64_t caricati = 0;            // cresce a ogni cartello nuovo: se non cambia niente non si ridisegna
    HRESULT disegna(int w, int h, const std::vector<Strato> &strati, Cartello *copia = nullptr);
    bool haVideo() const { return dal_.pronta; }
    ID3D11Device *dispositivo() const { return dev_; }
    // Secondo schermo (HDMI): una seconda finestra senza bordi, solo video a tutto schermo.
    HRESULT apriEsterno(HWND f);
    void chiudiEsterno();
    bool esternoAperto() const { return sc2_ != nullptr; }
    enum Cosa { kGrezzo, kUscita, kRivisto };
    HRESULT disegnaEsterno(Cosa cosa);
    Uscita &uscita() { return uscita_; }
private:
    HRESULT prepara();
    bool tessitura(int w, int h, DXGI_FORMAT fmt, ID3D11Texture2D **t, ID3D11ShaderResourceView **v);
    bool scrivi(ID3D11Texture2D *t, const uint8_t *src, int riga, int byte, int h);
    struct Yuv { ID3D11Texture2D *t[3] = {}; ID3D11ShaderResourceView *v[3] = {}; int w = 0, h = 0; bool pieno = false, pronta = false; };
    bool caricaIn(Yuv &y, const AVFrame *f);
    void rilasciaYuv(Yuv &y);
    void disegnaYuv(const Yuv &y, const RECT &r);
    void video(ID3D11ShaderResourceView *const *srv, int n, ID3D11PixelShader *ps, int vw, int vh, const RECT &r);
    ID3D11Device *dev_ = nullptr;
    ID3D11DeviceContext *ctx_ = nullptr;
    IDXGISwapChain1 *sc_ = nullptr, *sc2_ = nullptr;
    HWND f2_ = nullptr;
    int w2_ = 0, h2_ = 0;
    IDXGIFactory2 *fabbrica() const;
    ID3D11VertexShader *vs_ = nullptr;
    ID3D11PixelShader *psVideo_ = nullptr, *psPiatto_ = nullptr, *psVelina_ = nullptr;
    ID3D11BlendState *misto_ = nullptr;             // velina sopra il video (alfa premoltiplicata)
    ID3D11SamplerState *sam_ = nullptr;
    ID3D11Buffer *cb_ = nullptr;
    Yuv dal_, riv_;                                  // dal vivo (grezzo) e rivisto
    ID3D11Texture2D *tc_[kSlot] = {};
    ID3D11ShaderResourceView *scv_[kSlot] = {};
    int cw_[kSlot] = {}, ch_[kSlot] = {};
    int w_ = 0, h_ = 0;
    Uscita uscita_;
    ID3D11Texture2D *tg_ = nullptr;                  // grezzoBGRA()
    ID3D11RenderTargetView *rtg_ = nullptr;
    int gw_ = 0, gh_ = 0;
};
