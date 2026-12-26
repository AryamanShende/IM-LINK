#pragma once
#include <cstdint>
#include <functional>
#include <vector>
struct AVCodecContext;
struct AVCodecParserContext;
struct AVPacket;
struct AVFrame;

class Decoder {
public:
    std::function<void(const AVFrame *)> immagine;    // valida solo durante la chiamata (o con av_frame_ref)
    bool apri();
    int larghezza() const, altezza() const;           // dell'ultima immagine, 0 se nessuna
    void riparti();                                   // dopo un salto nei dati
    void dai(const uint8_t *dati, size_t n);
private:
    AVCodecContext *c_ = nullptr;
    AVCodecParserContext *p_ = nullptr;
    AVPacket *pkt_ = nullptr;
    AVFrame *f_ = nullptr;
    std::vector<uint8_t> buf_;
    int modo_ = 0;
    bool apriCon(int m);
};
