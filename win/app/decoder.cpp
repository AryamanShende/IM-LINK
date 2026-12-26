// Come mac/app/decoder.c: i goggles mandano una sola immagine intera all'inizio, poi aggiornamenti a
// strisce. libavcodec con SHOW_ALL ricompone l'immagine anche a metà. Un solo thread: ogni thread in
// più aggiunge un fotogramma di ritardo.
#include "decoder.h"
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <thread>
extern "C" {
#include <libavcodec/avcodec.h>
}

bool Decoder::apri() {
    av_log_set_level(getenv("IMLINK_LOG") ? AV_LOG_WARNING : AV_LOG_QUIET);   // IMLINK_LOG=1: messaggi di FFmpeg (prove)
    pkt_ = av_packet_alloc();
    f_ = av_frame_alloc();
    return pkt_ && f_ && apriCon(0);
}

bool Decoder::apriCon(int m) {
    av_parser_close(p_); p_ = nullptr;
    avcodec_free_context(&c_);
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (!codec) return false;
    p_ = av_parser_init(codec->id);
    c_ = avcodec_alloc_context3(codec);
    if (!p_ || !c_) return false;
    c_->thread_count = 1;
    c_->thread_type = FF_THREAD_SLICE;
    c_->flags |= AV_CODEC_FLAG_OUTPUT_CORRUPT;
    c_->flags2 |= AV_CODEC_FLAG2_SHOW_ALL;
    modo_ = m;
    return avcodec_open2(c_, codec, nullptr) >= 0;
}


int Decoder::larghezza() const { return c_ ? c_->width : 0; }
int Decoder::altezza() const { return c_ ? c_->height : 0; }

void Decoder::riparti() {
    // Solo il parser: le immagini di riferimento restano, così lo schermo non torna grigio.
    av_parser_close(p_);
    p_ = av_parser_init(AV_CODEC_ID_H264);
}

void Decoder::dai(const uint8_t *dati, size_t n) {
    buf_.resize(n + AV_INPUT_BUFFER_PADDING_SIZE);
    std::memcpy(buf_.data(), dati, n);
    std::memset(buf_.data() + n, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    const uint8_t *q = buf_.data();
    int resta = int(n);
    while (resta > 0) {
        uint8_t *out = nullptr;
        int m = 0;
        const int usati = av_parser_parse2(p_, c_, &out, &m, q, resta, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if (usati < 0) return;
        q += usati; resta -= usati;
        if (m > 0) {
            pkt_->data = out; pkt_->size = m;
            avcodec_send_packet(c_, pkt_);          // un errore riguarda solo questo fotogramma
            while (avcodec_receive_frame(c_, f_) >= 0) {
                if (immagine) immagine(f_);
                av_frame_unref(f_);
            }
        } else if (usati == 0) return;
    }
}
