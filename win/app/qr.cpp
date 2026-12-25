// QR versione 3-M secondo la norma ISO/IEC 18004: 70 codewords, 44 di dati e 26 di correzione (Reed-Solomon in
// GF(256), polinomio 0x11D), un blocco solo. Si provano le 8 maschere e si tiene quella con meno penalità.
#include "qr.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace {
constexpr int kLato = 29, kDati = 44, kCorrezione = 26;

uint8_t per(uint8_t a, uint8_t b) {                  // moltiplicazione in GF(256)
    int r = 0;
    for (int i = 7; i >= 0; i--) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        r ^= ((b >> i) & 1) * a;
    }
    return uint8_t(r);
}

std::vector<uint8_t> correzione(const std::vector<uint8_t> &dati) {
    std::vector<uint8_t> g(kCorrezione, 0);          // generatore: prodotto di (x - 2^i), i = 0..25
    g[kCorrezione - 1] = 1;
    uint8_t radice = 1;
    for (int i = 0; i < kCorrezione; i++) {
        for (int j = 0; j < kCorrezione; j++) {
            g[size_t(j)] = per(g[size_t(j)], radice);
            if (j + 1 < kCorrezione) g[size_t(j)] ^= g[size_t(j) + 1];
        }
        radice = per(radice, 2);
    }
    std::vector<uint8_t> r(kCorrezione, 0);
    for (uint8_t b : dati) {
        const uint8_t f = b ^ r[0];
        r.erase(r.begin());
        r.push_back(0);
        for (int j = 0; j < kCorrezione; j++) r[size_t(j)] ^= per(g[size_t(j)], f);
    }
    return r;
}

struct Matrice {
    bool m[kLato][kLato] = {}, fisso[kLato][kLato] = {};
    void metti(int x, int y, bool nero) { m[y][x] = nero; fisso[y][x] = true; }
};

void funzioni(Matrice &q) {
    for (int i = 0; i < kLato; i++) { q.metti(6, i, i % 2 == 0); q.metti(i, 6, i % 2 == 0); }   // linee di temporizzazione
    auto cercatore = [&](int cx, int cy) {
        for (int dy = -4; dy <= 4; dy++)
            for (int dx = -4; dx <= 4; dx++) {
                const int x = cx + dx, y = cy + dy;
                if (x < 0 || y < 0 || x >= kLato || y >= kLato) continue;
                const int d = std::max(std::abs(dx), std::abs(dy));
                q.metti(x, y, d != 2 && d != 4);
            }
    };
    cercatore(3, 3); cercatore(kLato - 4, 3); cercatore(3, kLato - 4);
    for (int dy = -2; dy <= 2; dy++)                 // allineamento della versione 3, al centro (22, 22)
        for (int dx = -2; dx <= 2; dx++) q.metti(22 + dx, 22 + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
    for (int i = 0; i < 9; i++) { if (!q.fisso[8][i]) q.metti(i, 8, false); if (!q.fisso[i][8]) q.metti(8, i, false); }   // posti del formato
    for (int i = 0; i < 8; i++) { q.metti(kLato - 1 - i, 8, false); q.metti(8, kLato - 1 - i, false); }
    q.metti(8, kLato - 8, true);                     // modulo sempre nero
}

void formato(Matrice &q, int maschera) {
    const int d = (0 << 3) | maschera;               // correzione M = 00
    int r = d;
    for (int i = 0; i < 10; i++) r = (r << 1) ^ ((r >> 9) * 0x537);
    const int b = ((d << 10) | r) ^ 0x5412;
    auto bit = [&](int i) { return ((b >> i) & 1) != 0; };
    for (int i = 0; i <= 5; i++) q.m[i][8] = bit(i);
    q.m[7][8] = bit(6); q.m[8][8] = bit(7); q.m[8][7] = bit(8);
    for (int i = 9; i < 15; i++) q.m[8][14 - i] = bit(i);
    for (int i = 0; i < 8; i++) q.m[8][kLato - 1 - i] = bit(i);
    for (int i = 8; i < 15; i++) q.m[kLato - 15 + i][8] = bit(i);
}

bool inverte(int maschera, int x, int y) {
    switch (maschera) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}

int penalita(const Matrice &q) {
    int p = 0;
    for (int righe = 0; righe < 2; righe++)          // 5 o più uguali di fila, e il motivo 1:1:3:1:1 dei cercatori
        for (int a = 0; a < kLato; a++) {
            int n = 0;
            bool prima = false;
            for (int b = 0; b < kLato; b++) {
                const bool c = righe ? q.m[a][b] : q.m[b][a];
                if (b > 0 && c == prima) n++; else { if (n >= 5) p += n - 2; n = 1; }
                prima = c;
                if (b >= 6) {
                    bool s[7];
                    for (int k = 0; k < 7; k++) s[k] = righe ? q.m[a][b - 6 + k] : q.m[b - 6 + k][a];
                    if (s[0] && !s[1] && s[2] && s[3] && s[4] && !s[5] && s[6]) p += 40;
                }
            }
            if (n >= 5) p += n - 2;
        }
    int neri = 0;
    for (int y = 0; y < kLato; y++)
        for (int x = 0; x < kLato; x++) {
            neri += q.m[y][x];
            if (x + 1 < kLato && y + 1 < kLato && q.m[y][x] == q.m[y][x + 1] && q.m[y][x] == q.m[y + 1][x] && q.m[y][x] == q.m[y + 1][x + 1]) p += 3;
        }
    p += std::abs(neri * 20 - kLato * kLato * 10) / (kLato * kLato) * 10;
    return p;
}
}  // namespace

std::vector<bool> codiceQR(const std::string &testo, int &lato) {
    lato = 0;
    if (testo.size() > 42) return {};
    // dati: modo byte (0100), lunghezza su 8 bit, i byte, terminatore, riempimento 0xEC 0x11
    std::vector<bool> bit;
    auto scrivi = [&](unsigned v, int n) { for (int i = n - 1; i >= 0; i--) bit.push_back(((v >> i) & 1) != 0); };
    scrivi(4, 4);
    scrivi(unsigned(testo.size()), 8);
    for (unsigned char c : testo) scrivi(c, 8);
    for (int i = 0; i < 4 && int(bit.size()) < kDati * 8; i++) bit.push_back(false);
    while (bit.size() % 8) bit.push_back(false);
    std::vector<uint8_t> parole;
    for (size_t i = 0; i < bit.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; k++) b = uint8_t(b << 1 | bit[i + size_t(k)]);
        parole.push_back(b);
    }
    for (bool alterna = true; parole.size() < size_t(kDati); alterna = !alterna) parole.push_back(alterna ? 0xEC : 0x11);
    const std::vector<uint8_t> ec = correzione(parole);
    parole.insert(parole.end(), ec.begin(), ec.end());

    Matrice base;
    funzioni(base);
    // a zig-zag dal basso a destra, due colonne alla volta, saltando la colonna 6
    size_t i = 0;
    for (int destra = kLato - 1; destra >= 1; destra -= 2) {
        if (destra == 6) destra = 5;
        for (int v = 0; v < kLato; v++)
            for (int j = 0; j < 2; j++) {
                const int x = destra - j;
                const bool su = ((destra + 1) & 2) == 0;
                const int y = su ? kLato - 1 - v : v;
                if (base.fisso[y][x]) continue;
                if (i < parole.size() * 8) base.m[y][x] = ((parole[i >> 3] >> (7 - (i & 7))) & 1) != 0;
                i++;
            }
    }
    Matrice migliore;
    int minima = -1;
    for (int k = 0; k < 8; k++) {
        Matrice q = base;
        for (int y = 0; y < kLato; y++)
            for (int x = 0; x < kLato; x++)
                if (!q.fisso[y][x] && inverte(k, x, y)) q.m[y][x] = !q.m[y][x];
        formato(q, k);
        const int p = penalita(q);
        if (minima < 0 || p < minima) { minima = p; migliore = q; }
    }
    lato = kLato;
    std::vector<bool> r(size_t(kLato * kLato));
    for (int y = 0; y < kLato; y++)
        for (int x = 0; x < kLato; x++) r[size_t(y * kLato + x)] = migliore.m[y][x];
    return r;
}
