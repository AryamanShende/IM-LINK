// Come mac/app/decoder.c: i goggles mandano una sola immagine intera all'inizio, poi aggiornamenti a
// strisce. libavcodec con SHOW_ALL ricompone l'immagine anche a metà. Un solo thread: ogni thread in
// più aggiunge un fotogramma di ritardo. IM-TAP (flusso del drone dai goggles con IM-TAP): vedi modo().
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
    const bool hevc = m == 1;
    const AVCodec *codec = avcodec_find_decoder(hevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
    if (!codec) return false;
    p_ = av_parser_init(codec->id);
    c_ = avcodec_alloc_context3(codec);
    if (!p_ || !c_) return false;
    // IM-TAP, come il Mac dal 17 dic 2026: sempre software con OUTPUT_CORRUPT + SHOW_ALL qui sotto (l'H.264
    // del tap può essere Open-GOP). Modo 1, H.265: con la O4 a potenza piena arriva 1440x1080 a 100 fps,
    // ~66 Mbit/s, 10 slice (Mac 18 dic). Con 2 thread per immagine non ce la fa (M1: 94 fps), la coda salta
    // e l'immagine resta a blocchi; come il Mac (build 20261218.0920) thread per immagine secondo i core,
    // da 4 a 6 (~5 immagini di ritardo, 50 ms a 100 fps). Modo 2, H.264 (High): thread per slice.
    const int core = int(std::thread::hardware_concurrency());
    c_->thread_count = m == 2 ? 5 : hevc ? std::clamp(core, 4, 6) : 1;
    c_->thread_type = m == 2 ? FF_THREAD_SLICE : hevc ? FF_THREAD_FRAME : FF_THREAD_SLICE;
    c_->flags |= AV_CODEC_FLAG_OUTPUT_CORRUPT;
    c_->flags2 |= AV_CODEC_FLAG2_SHOW_ALL;
    modo_ = m;
    return avcodec_open2(c_, codec, nullptr) >= 0;
}

void Decoder::modo(int m) {
    if (m != modo_) apriCon(m);
}

int Decoder::larghezza() const { return c_ ? c_->width : 0; }
int Decoder::altezza() const { return c_ ? c_->height : 0; }

void Decoder::riparti() {
    // Solo il parser: le immagini di riferimento restano, così lo schermo non torna grigio.
    av_parser_close(p_);
    p_ = av_parser_init(modo_ == 1 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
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
            if (pacchetto) pacchetto(out, m, modo_ == 1);
            pkt_->data = out; pkt_->size = m;
            avcodec_send_packet(c_, pkt_);          // un errore riguarda solo questo fotogramma
            while (avcodec_receive_frame(c_, f_) >= 0) {
                if (immagine) immagine(f_);
                av_frame_unref(f_);
            }
        } else if (usati == 0) return;
    }
}
