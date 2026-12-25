#include "pannello.h"
#include "qr.h"
#include "diretta.h"
#include "ricevitore.h"

namespace {
const char *const kIndirizziTap[4] = { "auto", "192.168.60.2:5901", "192.168.2.1:5901", "127.0.0.1:5901" };
int indiceTap(const std::string &a) {
    for (int i = 0; i < 4; i++) if (a == kIndirizziTap[i]) return i;
    return -1;
}
}  // namespace
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr COLORREF kGiallo = RGB(0xfe, 0xd4, 0x01), kSfondo = RGB(23, 23, 23), kControllo = RGB(58, 58, 60),
                   kBianco = RGB(255, 255, 255), kSecondario = RGB(152, 152, 157),
                   kSpento = RGB(80, 80, 84), kLinea = RGB(50, 50, 52),
                   kRosso = RGB(0xff, 0x45, 0x3a), kRossoScuro = RGB(140, 0, 0);

struct Penna {
    HDC dc;
    int dpi;
    int k(int n) const { return MulDiv(n, dpi, 96); }
    void testo(RECT r, const std::wstring &t, int pt, int peso, COLORREF c, UINT come) const {
        HFONT f = CreateFontW(-k(pt), 0, 0, 0, peso, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ v = SelectObject(dc, f);
        SetTextColor(dc, c);
        DrawTextW(dc, t.c_str(), -1, &r, come | DT_NOPREFIX);
        SelectObject(dc, v);
        DeleteObject(f);
    }
    /// Testo centrato con la tazza ☕ in fondo: Segoe UI non ce l'ha, la tazza si disegna con Segoe UI Emoji (Windows 8.1 e dopo).
    void testoTazza(RECT r, const std::wstring &t, int pt, int peso, COLORREF c) const {
        HFONT f = CreateFontW(-k(pt), 0, 0, 0, peso, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HFONT e = CreateFontW(-k(pt), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Emoji");
        const std::wstring tazza = L"\u2615";
        SIZE a = {}, b = {};
        HGDIOBJ v = SelectObject(dc, f);
        GetTextExtentPoint32W(dc, t.c_str(), int(t.size()), &a);
        SelectObject(dc, e);
        GetTextExtentPoint32W(dc, tazza.c_str(), 1, &b);
        const int x0 = (r.left + r.right - a.cx - k(5) - b.cx) / 2;
        SetTextColor(dc, c);
        RECT rt = { x0 + a.cx + k(5), r.top, r.right, r.bottom };
        DrawTextW(dc, tazza.c_str(), 1, &rt, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, f);
        RECT rs = { x0, r.top, x0 + a.cx + k(2), r.bottom };
        DrawTextW(dc, t.c_str(), -1, &rs, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, v);
        DeleteObject(f);
        DeleteObject(e);
    }
    int altezzaTesto(int w, const std::wstring &t, int pt) const {
        RECT r = { 0, 0, w, 0 };
        HFONT f = CreateFontW(-k(pt), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ v = SelectObject(dc, f);
        DrawTextW(dc, t.c_str(), -1, &r, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        SelectObject(dc, v);
        DeleteObject(f);
        return r.bottom;
    }
    void tondo(RECT r, int raggio, COLORREF c) const {
        HBRUSH b = CreateSolidBrush(c);
        HGDIOBJ vb = SelectObject(dc, b), vp = SelectObject(dc, GetStockObject(NULL_PEN));
        RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, raggio, raggio);
        SelectObject(dc, vp); SelectObject(dc, vb);
        DeleteObject(b);
    }
};

std::wstring nomeDi(const std::wstring &p) { return p.substr(p.find_last_of(L"\\/") + 1); }

}  // namespace

bool Pannello::attivo(Id id) const {
    switch (id) {
    case kSalva: case kRallenty: return imp.replay;
    case kIntensita: return imp.stab != 0;
    case kCampo: return imp.fisheye;
    // Framing sposta il taglio solo in 9:16 e 1:1 (o con lo zoom): in 4:3 e 16:9 non sposterebbe niente, come il Mac
    case kInquadra: case kCentra: return imp.formato >= 2 || imp.zoom > 1;
    case kAzzera: return imp.luminosita != 0 || imp.contrasto != 1 || imp.saturazione != 1;
    case kLutForza: return !imp.lut.empty();
    case kAngolo: case kLogoDim: return imp.logo;
    case kHdmiSorgente: return !imp.hdmiSchermo.empty();
    case kServizio: case kQualita: case kChiave: case kFormato: return !inDiretta;   // non si cambiano in onda
    case kMicVol: return !imp.mic.empty();
    case kTapIndirizzo: return imp.imtap && !imp.integra && !imp.autoUsb;   // Integra e Auto: cavo USB-C, niente indirizzo
    case kMusicaVol: return !imp.musica.empty();
    default: return true;
    }
}

double Pannello::valore(Id id, double &mn, double &mx) const {
    mn = 0; mx = 1;
    switch (id) {
    case kIntensita: return imp.intensita;
    case kCampo: mn = 120; mx = 175; return imp.campoLente;
    case kZoom: mn = 1; mx = 2; return imp.zoom;
    case kInquadra: mn = -1; return imp.inquadratura;
    case kLum: mn = -1; return imp.luminosita;
    case kCon: mx = 2; return imp.contrasto;
    case kSat: mx = 2; return imp.saturazione;
    case kLutForza: return imp.lutForza;
    case kLogoDim: mn = 0.5; mx = 2; return imp.logoDim;
    case kMicVol: mx = 2; return imp.micVol;
    case kMusicaVol: return imp.musicaVol;
    default: return 0;
    }
}

void Pannello::metti(Id id, double v) {
    const double c = std::round(v * 100) / 100;        // passi dell'1%: così si torna esattamente a "com'è"
    switch (id) {
    case kIntensita: imp.intensita = v; break;
    case kCampo: imp.campoLente = std::round(v); break;
    case kZoom: imp.zoom = c; break;
    case kInquadra: imp.inquadratura = v; break;
    case kLum: imp.luminosita = c; break;
    case kCon: imp.contrasto = c; break;
    case kSat: imp.saturazione = c; break;
    case kLutForza: imp.lutForza = v; break;
    case kLogoDim: imp.logoDim = c; break;
    case kMicVol: imp.micVol = c; break;
    case kMusicaVol: imp.musicaVol = c; break;
    default: break;
    }
}

std::vector<std::wstring> Pannello::voci(Id id) const {
    switch (id) {
    case kRegistra: return { L"Output (as set here)", L"Original from goggles", L"Both (two files)", L"Whole window (with panel)" };
    case kStab: return { L"Off", L"Instant (no delay)", L"Smooth (+0.1–0.2 s)" };
    case kFormato: return { nomeFormato(0), nomeFormato(1), nomeFormato(2), nomeFormato(3) };
    case kAngolo: return { L"Top left", L"Top right", L"Bottom left", L"Bottom right" };
    case kLut: {
        std::vector<std::wstring> v = { L"Off" };
        if (!imp.lut.empty()) v.push_back(nomeDi(imp.lut));
        v.push_back(L"Choose .cube file…");
        return v;
    }
    case kHdmiSorgente: return { L"Output (clean, as set here)", L"Raw video (lowest delay)" };
    case kFinestra: return { L"OSD and Regia (W switches)", L"OSD only", L"Regia only" };
    // come il Mac (21 dic 2026): modello dei goggles · sorgente. La scelta si salva coi flag, non col nome.
    case kSorgente: return { L"Auto (USB)", L"G3 \u00B7 DJI liveview", L"G3 / N3 \u00B7 IM-TAP", L"INTEGRA \u00B7 IM-TAP" };
    case kTapIndirizzo: {
        if (imp.autoUsb) return { L"USB-C cable" };                // Auto: solo cavo, mai un indirizzo Wi-Fi salvato
        std::vector<std::wstring> v = { L"Auto (cable, Wi-Fi, adb)", L"192.168.60.2:5901 (USB-C cable)",
                                        L"192.168.2.1:5901 (goggles Wi-Fi)", L"127.0.0.1:5901 (adb)" };
        if (indiceTap(imp.imtapIndirizzo) < 0) v.push_back(std::wstring(imp.imtapIndirizzo.begin(), imp.imtapIndirizzo.end()));
        return v;
    }
    case kServizio: return { kServizi[0].nome, kServizi[1].nome, kServizi[2].nome, kServizi[3].nome };
    case kQualita: {
        std::vector<std::wstring> v;
        for (int q : kQualitaKbit) { wchar_t t[32]; swprintf(t, 32, L"%g Mbit/s", q / 1000.0); v.push_back(t); }
        return v;
    }
    case kMic: {
        std::vector<std::wstring> v = { L"Off" };
        bool trovato = false;
        for (const auto &m : microfoni) { v.push_back(m.second); trovato |= m.first == imp.mic; }
        if (!imp.mic.empty() && !trovato) v.push_back(L"Not connected");
        return v;
    }
    case kMusica: {
        std::vector<std::wstring> v = { L"Off" };
        if (!imp.musica.empty()) v.push_back(nomeDi(imp.musica));
        v.push_back(L"Choose audio file…");
        return v;
    }
    case kHdmi: {
        std::vector<std::wstring> v = { L"Off" };
        if (schermi.empty()) v.push_back(L"No external screen");
        for (const std::wstring &n : schermi) v.push_back(n);
        if (!imp.hdmiSchermo.empty() && std::find(schermi.begin(), schermi.end(), imp.hdmiSchermo) == schermi.end())
            v.push_back(imp.hdmiSchermo + L" (not connected)");
        return v;
    }
    case kLogoImg: {
        std::vector<std::wstring> v = { L"IMFPV" };
        if (!imp.logoFile.empty()) v.push_back(imp.logoNome);
        v.push_back(L"Choose image…");
        return v;
    }
    default: return {};
    }
}

int Pannello::scelta(Id id) const {
    switch (id) {
    case kRegistra: return imp.registra;
    case kStab: return imp.stab;
    case kFormato: return imp.formato;
    case kAngolo: return imp.angoloLogo;
    case kLut: return imp.lut.empty() ? 0 : 1;
    case kLogoImg: return imp.logoMio && !imp.logoFile.empty() ? 1 : 0;
    case kHdmiSorgente: return imp.hdmiUscita ? 0 : 1;
    case kFinestra: return std::clamp(imp.finestra, 0, 2);
    case kSorgente: return imp.autoUsb ? 0 : imp.imtap ? (imp.integra ? 3 : 2) : 1;
    case kTapIndirizzo: {
        if (imp.autoUsb) return 0;
        const int i = indiceTap(imp.imtapIndirizzo); return i < 0 ? 4 : i;
    }
    case kServizio: return imp.servizio;
    case kQualita: for (int i = 0; i < 4; i++) if (kQualitaKbit[i] == imp.kbit) return i; return 2;
    case kMic: {
        if (imp.mic.empty()) return 0;
        for (size_t i = 0; i < microfoni.size(); i++) if (microfoni[i].first == imp.mic) return int(i) + 1;
        return int(microfoni.size()) + 1;                          // "Not connected"
    }
    case kMusica: return imp.musica.empty() ? 0 : 1;
    case kHdmi: {
        if (imp.hdmiSchermo.empty()) return 0;
        const auto i = std::find(schermi.begin(), schermi.end(), imp.hdmiSchermo);
        if (i != schermi.end()) return int(i - schermi.begin()) + 1;
        return int(voci(kHdmi).size()) - 1;                        // "(not connected)"
    }
    default: return 0;
    }
}

std::wstring Pannello::scegliFile(HWND f, int tipo) {
    wchar_t nome[MAX_PATH] = L"";
    OPENFILENAMEW o = { sizeof o };
    o.hwndOwner = f;
    static const wchar_t *filtri[4] = { L"3D LUT (*.cube)\0*.cube\0", L"Images (PNG, JPG, BMP)\0*.png;*.jpg;*.jpeg;*.bmp\0",
                                        L"Audio (MP3, M4A, AAC, WAV, FLAC, OGG)\0*.mp3;*.m4a;*.aac;*.wav;*.flac;*.ogg\0",
                                        L"Google\u2019s platform-tools zip, or adb.exe\0platform-tools*.zip;adb.exe\0All zip files\0*.zip\0" };
    static const wchar_t *titoli[4] = { L"Choose a 3D LUT (.cube) for the output video",
                                        L"Choose your logo. A PNG with a transparent background works best.",
                                        L"Choose music for the live stream (it loops)",
                                        L"Choose the platform-tools zip you downloaded from Google" };
    o.lpstrFilter = filtri[tipo];
    o.lpstrFile = nome;
    o.nMaxFile = MAX_PATH;
    o.lpstrTitle = titoli[tipo];
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return GetOpenFileNameW(&o) ? std::wstring(nome) : std::wstring();
}

int Pannello::scegli(HWND f, Id id, int k) {
    const int n = int(voci(id).size());
    switch (id) {
    case kRegistra: imp.registra = k; break;
    case kStab: imp.stab = k; break;
    case kFormato: imp.formato = k; break;
    case kAngolo: imp.angoloLogo = k; break;
    case kHdmiSorgente: imp.hdmiUscita = k == 0; break;
    case kFinestra: imp.finestra = k; if (k) imp.regia = k == 2; break;
    case kSorgente:
        // 0 Auto (USB): finché Auto non vede goggles sul cavo resta la liveview DJI, solo sul cavo (come il Mac)
        if (k == 0) { if (!imp.autoUsb) imp.applicaAuto(-1); imp.autoUsb = true; }
        else { imp.autoUsb = false; imp.imtap = k >= 2; imp.integra = k == 3; }
        integraScollega(false);                      // scegliendo la sorgente si ricollega
        break;
    case kTapIndirizzo: if (k < 4) imp.imtapIndirizzo = kIndirizziTap[k]; break;
    case kServizio: imp.servizio = std::clamp(k, 0, 3); break;
    case kQualita: imp.kbit = kQualitaKbit[std::clamp(k, 0, 3)]; break;
    case kMic:
        if (k == 0) imp.mic.clear();
        else if (k - 1 < int(microfoni.size())) imp.mic = microfoni[size_t(k - 1)].first;
        else return nulla;
        break;
    case kMusica:
        if (k == n - 1) {
            const std::wstring s = scegliFile(f, 2);
            if (s.empty()) return nulla;
            imp.musica = s;
        } else if (k == 0) imp.musica.clear();
        break;
    case kHdmi: {
        if (k == 0) imp.hdmiSchermo.clear();
        else if (!schermi.empty() && k - 1 < int(schermi.size())) imp.hdmiSchermo = schermi[size_t(k - 1)];
        else return nulla;                                         // "No external screen" o "(not connected)"
        break;
    }
    case kLut:
        if (k == n - 1) {
            const std::wstring s = scegliFile(f, 0);
            if (s.empty()) return nulla;
            imp.lut = s; imp.lutForza = 1;
        } else if (k == 0) imp.lut.clear();
        break;
    case kLogoImg:
        if (k == n - 1) {
            const std::wstring s = scegliFile(f, 1);
            if (s.empty()) return nulla;
            // se ne tiene una copia: il logo resta anche se poi sposti o cancelli il file originale
            const size_t p = s.find_last_of(L'.');
            const std::wstring est = p == std::wstring::npos ? L".png" : s.substr(p);
            const std::wstring copia = Impostazioni::cartella() + L"\\logo-" + std::to_wstring(GetTickCount64()) + est;
            if (!CopyFileW(s.c_str(), copia.c_str(), FALSE)) return nulla;
            const std::wstring vecchio = imp.logoFile;
            imp.logoFile = copia; imp.logoNome = nomeDi(s); imp.logoMio = true; imp.logo = true;
            if (!vecchio.empty() && vecchio.rfind(Impostazioni::cartella(), 0) == 0) DeleteFileW(vecchio.c_str());
        } else imp.logoMio = k == 1;
        break;
    default: return nulla;
    }
    return cambiate;
}

void Pannello::cursoreA(const Zona &z, int x) {
    double mn, mx;
    valore(z.id, mn, mx);
    const int m = MulDiv(7, dpi_, 96);
    const double t = std::clamp(double(x - z.r.left - m) / std::max(1L, z.r.right - z.r.left - 2 * m), 0.0, 1.0);
    metti(z.id, mn + t * (mx - mn));
}

const wchar_t *const *Pannello::nomiSchede() {
    static const wchar_t *const n[kSchede] = { L"Source", L"Image", L"Color", L"Record", L"Live", L"Phones", L"Output" };
    return n;
}

namespace {
/// Icone della colonna (Segoe MDL2 Assets, in Windows 10 e 11) e suggerimenti, come Pannello.voci del Mac.
const wchar_t *const kIcone[Pannello::kSchede] = { L"\uE88E", L"\uE722", L"\uE9E9", L"\uE7C8", L"\uEC05", L"\uED14", L"\uE7F4" };
const wchar_t *const kAiutiSezioni[Pannello::kSchede] = {
    L"Where the video comes from", L"Stabilization, lens, zoom and format", L"Color, LUT and logo",
    L"What gets recorded, replay and recordings folder", L"Live streaming, microphone and music", L"Share the video to phones with a QR code", L"Window layout, OBS and second screen",
};
}  // namespace

const wchar_t *Pannello::aiuto(int x, int y) const {
    if (x >= wContenuto_) {
        for (int i = 0; i < kSchede; i++) if (PtInRect(&schede_[i], POINT{ x, y })) return kAiutiSezioni[i];
        return nullptr;
    }
    if (y < altoSchede_) return nullptr;
    for (const Zona &z : zone_)
        if (z.aiuto && PtInRect(&z.r, POINT{ x, y })) return z.aiuto;
    return nullptr;
}

bool Pannello::cliccabile(int x, int y) const {
    if (x >= wContenuto_) {
        for (const RECT &r : schede_) if (PtInRect(&r, POINT{ x, y })) return true;
        return false;
    }
    if (y < altoSchede_) return false;
    for (const Zona &z : zone_) if (z.attivo && z.tipo != testo && PtInRect(&z.r, POINT{ x, y })) return true;
    return false;
}

bool Pannello::passa(int x, int y) {
    int n = -1;
    for (int i = 0; i < kSchede && x >= wContenuto_; i++) if (PtInRect(&schede_[i], POINT{ x, y })) n = i;
    if (n == sopra_) return false;
    sopra_ = n;
    return true;
}

int Pannello::mouse(HWND f, UINT msg, int x, int y, int ruota) {
    // colonna di icone: apre la sezione, ripremendola si chiude. Un clic qui vale sempre, anche se un cursore era rimasto
    // "preso" (il rilascio del mouse perso fuori dal pannello lo lasciava preso e le icone non rispondevano più).
    if (x >= wContenuto_ && (preso_ < 0 || msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK)) {
        if (msg != WM_LBUTTONDOWN && msg != WM_LBUTTONDBLCLK) return nulla;
        if (preso_ >= 0) { preso_ = -1; if (GetCapture() == f) ReleaseCapture(); }
        for (int i = 0; i < kSchede; i++) {
            if (!PtInRect(&schede_[i], POINT{ x, y })) continue;
            if (aperto && i == imp.scheda) return apriChiudi;
            imp.scheda = i; scorri_ = 0;
            return aperto ? cambiate : cambiate | apriChiudi;
        }
        return nulla;
    }
    if (msg == WM_MOUSEWHEEL) {
        scorri_ = std::clamp(scorri_ - ruota * MulDiv(60, dpi_, 96), 0, std::max(0, alto_ - h_));
        return ridisegna;
    }
    if (msg == WM_MOUSEMOVE) {
        if (preso_ < 0 || preso_ >= int(zone_.size())) return nulla;
        cursoreA(zone_[size_t(preso_)], x);
        return cambiate;
    }
    if (msg == WM_LBUTTONUP) {
        const bool era = preso_ >= 0;
        preso_ = -1;
        if (era) ReleaseCapture();
        return nulla;
    }
    if (msg != WM_LBUTTONDOWN && msg != WM_LBUTTONDBLCLK) return nulla;
    if (y < altoSchede_) return nulla;
    for (size_t i = 0; i < zone_.size(); i++) {
        const Zona &z = zone_[i];
        if (!z.attivo || !PtInRect(&z.r, POINT{ x, y })) continue;
        switch (z.tipo) {
        case testo: break;
        case cursore:
            preso_ = int(i);
            SetCapture(f);
            cursoreA(z, x);
            return cambiate;
        case casella:
            if (z.id == kReplay) imp.replay = !imp.replay;
            if (z.id == kFish) imp.fisheye = !imp.fisheye;
            if (z.id == kLogo) imp.logo = !imp.logo;
            if (z.id == kObs) imp.obs = !imp.obs;
            if (z.id == kCondividi) return telefoni;
            if (z.id == kTapAiuto) imp.tapAiuto = !imp.tapAiuto;
            return cambiate;
        case tendina: {
            const std::vector<std::wstring> v = voci(z.id);
            HMENU m = CreatePopupMenu();
            for (size_t k = 0; k < v.size(); k++) {
                const bool grigia = z.id == kHdmi && k > 0 && (schermi.empty() ? k == 1 : k > schermi.size());
                AppendMenuW(m, MF_STRING | (int(k) == scelta(z.id) ? MF_CHECKED : 0) | (grigia ? MF_GRAYED : 0), k + 1, v[k].c_str());
            }
            POINT p = { z.r.left, z.r.bottom };
            ClientToScreen(f, &p);
            RECT c;
            GetClientRect(f, &c);
            p.x += c.right - larghezza(dpi_);        // il pannello sta a destra
            const int k = int(TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, p.x, p.y, f, nullptr));
            DestroyMenu(m);
            return k > 0 ? scegli(f, z.id, k - 1) : nulla;
        }
        case pulsante:
            switch (z.id) {
            case kRec: return rec;
            case kVai: return vai;
            case kChiave: return chiave;
            case kSalva: return replay;
            case kRallenty: return rallenty;
            case kLogoScegli: return Azione(scegli(f, kLogoImg, int(voci(kLogoImg).size()) - 1) | ridisegna);
            case kIntero: return intero;
            case kCartella: return cartella;
            case kPrendiAdb:
                if (scaricoAdb() != 1 && MessageBoxW(f, L"IM-LINK downloads adb from Google (dl.google.com, 8 MB) and sets it up. Nothing to unzip or copy.\n\n"
                        L"adb is free and is covered by Google\u2019s Android SDK terms:\ndeveloper.android.com/studio/terms\n\nDownload it now?",
                        L"Install adb", MB_YESNO | MB_ICONQUESTION) == IDYES) scaricaAdb();
                return ridisegna;
            case kZipAdb: {
                const std::wstring z1 = scegliFile(f, 3);
                if (z1.empty()) return nulla;
                const std::wstring e = installaAdb(z1);
                if (!e.empty()) MessageBoxW(f, e.c_str(), L"IM-LINK Win", MB_OK | MB_ICONINFORMATION);
                return ridisegna;
            }
            case kGuida: {
                wchar_t e[MAX_PATH] = {};
                if (!GetModuleFileNameW(nullptr, e, MAX_PATH)) return nulla;
                std::wstring d(e);
                d.resize(d.rfind(L'\\') + 1);
                d += L"Manual.html";
                ShellExecuteW(f, L"open", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return nulla;
            }
            case kSupporto: ShellExecuteW(f, L"open", L"https://buymeacoffee.com/imfpv", nullptr, nullptr, SW_SHOWNORMAL); return nulla;
            case kRaw: imp.mostraUscita = false; return cambiate;
            case kOut: imp.mostraUscita = true; return cambiate;
            case kAzzera: imp.luminosita = 0; imp.contrasto = 1; imp.saturazione = 1; return cambiate;
            case kCentra: imp.inquadratura = 0; return cambiate;
            default: return nulla;
            }
        }
    }
    return nulla;
}

Cartello Pannello::disegna(int w, int h, int dpi) {
    Cartello c;
    dpi_ = dpi; h_ = h;
    zone_.clear();
    if (w < 1 || h < 1) return c;
    BITMAPINFO bi = {};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
    void *px = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
    if (!b) { DeleteDC(dc); return c; }
    HGDIOBJ vecchia = SelectObject(dc, b);
    SetBkMode(dc, TRANSPARENT);
    const Penna p{ dc, dpi };
    auto k = [&](int n) { return p.k(n); };
    RECT tutto = { 0, 0, w, h };
    HBRUSH sf = CreateSolidBrush(kSfondo);
    FillRect(dc, &tutto, sf);
    DeleteObject(sf);
    // colonna di icone a destra (Fianco.swift del Mac); il contenuto sta a sinistra, solo col pannello aperto
    const int wTutto = w, wf = std::min(w, fianco(dpi));
    w = aperto ? w - wf : 0;
    wContenuto_ = w;
    {
        RECT r = { w, 0, wTutto, h };
        HBRUSH b2 = CreateSolidBrush(RGB(20, 20, 20));
        FillRect(dc, &r, b2);
        DeleteObject(b2);
        RECT bordoF = { w, 0, w + 1, h };            // linea sul bordo sinistro: la colonna si stacca dal pannello
        HBRUSH b3 = CreateSolidBrush(RGB(44, 44, 44));
        FillRect(dc, &bordoF, b3);
        DeleteObject(b3);
        for (int i = 0; i < kSchede; i++) {
            const int vx = w + (wf - k(54)) / 2, vy = k(10) + i * (k(46) + k(4));
            const RECT v = { vx, vy, vx + k(54), vy + k(46) };
            schede_[i] = v;
            const bool sc = aperto && i == std::clamp(imp.scheda, 0, kSchede - 1), su = i == sopra_;
            // come Fianco.swift: riquadro sempre visibile (bianco al 6%), più chiaro col mouse sopra (10%),
            // giallo al 15% con la barretta gialla a sinistra quando la sezione è aperta
            p.tondo(v, k(16), sc ? RGB(55, 49, 17) : su ? RGB(44, 44, 44) : RGB(34, 34, 34));
            if (sc) p.tondo({ v.left + k(2), (v.top + v.bottom) / 2 - k(13), v.left + k(5), (v.top + v.bottom) / 2 + k(13) }, k(3), kGiallo);
            const COLORREF c = sc ? kGiallo : su ? kBianco : RGB(217, 217, 217);
            HFONT fi = CreateFontW(-k(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe MDL2 Assets");
            HGDIOBJ vf = SelectObject(dc, fi);
            SetTextColor(dc, c);
            RECT ri = { v.left, v.top + k(5), v.right, v.top + k(29) };
            DrawTextW(dc, kIcone[i], -1, &ri, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
            SelectObject(dc, vf);
            DeleteObject(fi);
            p.testo({ v.left - k(4), v.bottom - k(18), v.right + k(4), v.bottom - k(3) }, nomiSchede()[i], 10, FW_MEDIUM, c, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            // pallino: la funzione è accesa anche a sezione chiusa (registrazione rossa, diretta arancione, telefoni verde)
            const bool luce = (i == 3 && registrando) || (i == 4 && inDiretta) || (i == kTelefoni && telAcceso);
            if (luce) {
                HBRUSH bp = CreateSolidBrush(i == 3 ? kRosso : i == 4 ? RGB(0xff, 0x9f, 0x0a) : RGB(0x32, 0xd7, 0x4b));
                HGDIOBJ vb = SelectObject(dc, bp), vp = SelectObject(dc, GetStockObject(NULL_PEN));
                Ellipse(dc, v.right - k(16), v.top + k(5), v.right - k(9) + 1, v.top + k(12) + 1);
                SelectObject(dc, vp); SelectObject(dc, vb);
                DeleteObject(bp);
            }
        }
    }
    if (!aperto) {
        GdiFlush();
        c.w = wTutto; c.h = h;
        c.px.assign(static_cast<uint32_t *>(px), static_cast<uint32_t *>(px) + size_t(wTutto) * h);
        SelectObject(dc, vecchia);
        DeleteObject(b);
        DeleteDC(dc);
        return c;
    }
    // bordo sinistro, come il separatore del Mac
    RECT bordo = { 0, 0, 1, h };
    HBRUSH bl = CreateSolidBrush(kLinea);
    FillRect(dc, &bordo, bl);
    DeleteObject(bl);

    // Una sezione alla volta, come IM-LINK Mac: titoli gialli in maiuscolo, il testo lungo sta nei suggerimenti che
    // compaiono col mouse fermo.
    const int sx = k(14), interno = w - 2 * k(14), etichetta = k(80);
    const int altoSchede = k(8);
    altoSchede_ = altoSchede;
    if (provaScorri) { scorri_ = provaScorri; provaScorri = 0; }
    int y = altoSchede + k(8) - scorri_;
    auto zona = [&](Id id, Tipo t, RECT r, const wchar_t *aiuto = nullptr) {
        zone_.push_back({ id, t, r, attivo(id), aiuto });
        return attivo(id);
    };
    bool primo = true;
    auto gruppo = [&](const wchar_t *t) {
        if (!primo) y += k(11);
        primo = false;
        std::wstring m(t);
        CharUpperBuffW(m.data(), DWORD(m.size()));
        p.testo({ sx, y, sx + interno, y + k(16) }, m, 11, FW_BOLD, kGiallo, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        y += k(16) + k(6);
    };
    auto bottone = [&](Id id, RECT r, const std::wstring &t, COLORREF sfondo, int peso = FW_SEMIBOLD, const wchar_t *aiuto = nullptr) {
        const bool on = zona(id, pulsante, r, aiuto);
        p.tondo(r, k(10), on ? sfondo : RGB(40, 40, 42));
        p.testo(r, t, 12, peso, on ? kBianco : kSpento, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    };
    auto etichettaRiga = [&](const wchar_t *t, int alto, const wchar_t *aiuto) {
        RECT r = { sx, y, sx + etichetta, y + alto };
        if (aiuto) zone_.push_back({ kSorgente, testo, r, false, aiuto });
        p.testo(r, t, 12, FW_NORMAL, kSecondario, DT_SINGLELINE | DT_VCENTER);
    };
    auto tendinaIn = [&](Id id, RECT r, const wchar_t *aiuto = nullptr) {
        const bool on = zona(id, tendina, r, aiuto);
        p.tondo(r, k(8), on ? kControllo : RGB(40, 40, 42));
        const std::vector<std::wstring> v = voci(id);
        const int s = std::clamp(scelta(id), 0, int(v.size()) - 1);
        RECT t = { r.left + k(9), r.top, r.right - k(22), r.bottom };
        p.testo(t, v.empty() ? L"" : v[size_t(s)], 12, FW_NORMAL, on ? kBianco : kSpento, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        RECT f = { r.right - k(20), r.top, r.right - k(6), r.bottom };
        p.testo(f, L"▾", 12, FW_NORMAL, on ? kSecondario : kSpento, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    };
    auto rigaTendina = [&](const wchar_t *t, Id id, const wchar_t *aiuto = nullptr) {
        const int a = k(24);
        etichettaRiga(t, a, aiuto);
        tendinaIn(id, { sx + etichetta, y, sx + interno, y + a }, aiuto);
        y += a + k(7);
    };
    auto casellaIn = [&](Id id, int x0, const wchar_t *t, bool v, int x1, const wchar_t *aiuto = nullptr) {
        const int a = k(22), q = k(16);
        RECT r = { x0, y, x1, y + a };
        const bool on = zona(id, casella, r, aiuto);
        RECT b = { x0, y + (a - q) / 2, x0 + q, y + (a - q) / 2 + q };
        p.tondo(b, k(5), v ? (on ? kGiallo : kSpento) : kControllo);
        if (v) p.testo(b, L"✓", 11, FW_BOLD, RGB(20, 20, 20), DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        p.testo({ x0 + q + k(8), y, x1, y + a }, t, 12, FW_NORMAL, on ? kBianco : kSpento, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    };
    auto rigaCasella = [&](Id id, const wchar_t *t, bool v, const wchar_t *aiuto = nullptr) {
        casellaIn(id, sx, t, v, sx + interno, aiuto);
        y += k(22) + k(7);
    };
    auto rigaCursore = [&](const wchar_t *t, Id id, const wchar_t *formato, double scala, const wchar_t *aiuto = nullptr,
                           const wchar_t *tasto = nullptr, Id idTasto = kRec) {
        const int a = k(22), tw = tasto ? k(58) : 0, valW = k(44) + tw;
        etichettaRiga(t, a, aiuto);
        double mn, mx;
        const double v = valore(id, mn, mx);
        RECT r = { sx + etichetta, y, sx + interno - valW, y + a };
        const bool on = zona(id, cursore, r, aiuto);
        const int m = k(7), cy = y + a / 2;
        const int px0 = r.left + m, px1 = r.right - m;
        const int pos = px0 + int(std::lround((v - mn) / (mx - mn) * (px1 - px0)));
        p.tondo({ px0, cy - k(2), px1, cy + k(2) }, k(4), kControllo);
        p.tondo({ px0, cy - k(2), pos, cy + k(2) }, k(4), on ? kGiallo : kSpento);
        HBRUSH bb = CreateSolidBrush(on ? kBianco : kSpento);
        HGDIOBJ vb = SelectObject(dc, bb), vp = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, pos - m, cy - m, pos + m + 1, cy + m + 1);
        SelectObject(dc, vp); SelectObject(dc, vb);
        DeleteObject(bb);
        wchar_t s[32];
        swprintf(s, 32, formato, v * scala);
        p.testo({ sx + interno - valW, y, sx + interno - tw, y + a }, s, 11, FW_NORMAL, kSecondario, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        if (tasto) bottone(idTasto, { sx + interno - tw + k(8), y, sx + interno, y + a }, tasto, kControllo, FW_NORMAL);
        y += a + k(7);
    };

    switch (std::clamp(imp.scheda, 0, kSchede - 1)) {
    case 0:                                          // Source
        gruppo(L"Video source");
        rigaTendina(L"Video from", kSorgente, L"G3 \u00B7 DJI liveview: DJI Goggles 3, stock, about 10 Mbit/s, on Wi-Fi or USB-C. "
                                              L"G3 / N3 \u00B7 IM-TAP: DJI Goggles 3 or N3 with the IM-TAP mod, native video up to 60 Mbit/s."
                                              L" INTEGRA \u00B7 IM-TAP: DJI Goggles Integra with the IM-TAP mod (root) you installed yourself, "
                                              L"on the USB-C cable. IM-LINK reads the fast USB video if IM-TAP offers it, otherwise it turns on "
                                              L"the goggles\u2019 video dump through adb (keep the O4 at 25 Mbit/s or less) and turns it off when you change source."
                                              );
        rigaTendina(L"Address", kTapIndirizzo, L"IM-TAP stream address. Auto tries the USB-C cable, the goggles’ Wi-Fi and adb "
                                                L"(127.0.0.1, needs adb.exe).");
        {
        auto riga = [&](Id id, const wchar_t *t, const wchar_t *aiuto) {
            bottone(id, { sx, y, sx + interno, y + k(26) }, t, kControllo, FW_NORMAL, aiuto);
            y += k(26) + k(7);
        };
        auto bloccoAdb = [&] {
            const int sc = scaricoAdb();
            gruppo(sc == 1 ? L"Downloading adb from Google\u2026" : L"One thing is missing: adb (free)");
            bottone(kPrendiAdb, { sx, y, sx + interno, y + k(32) }, sc == 1 ? L"Please wait\u2026" : L"Install adb", kControllo, FW_SEMIBOLD,
                    L"Downloads it from Google (8 MB) and sets it up. Nothing to unzip or copy. You do it only once.");
            y += k(32) + k(7);
            if (sc >= 2) {
                p.testo({ sx, y, sx + interno, y + k(34) }, sc == 2 ? L"No internet: Google can\u2019t be reached. Check the connection and try again."
                                                                    : L"The download did not work. Try again, or choose the zip by hand.", 11, FW_NORMAL, kRosso, DT_WORDBREAK);
                y += k(34) + k(5);
            }
            if (sc != 1) riga(kZipAdb, L"I already have Google\u2019s zip\u2026", L"Choose the platform-tools zip as it is, without unzipping it: IM-LINK does the rest.");
        };
        if (imp.imtap && imp.integra) {              // quello che serve e dove prenderlo
            const int manca = integraManca();
            // lista di controllo: verde solo quello che l'app ha visto davvero, grigio quello che non può ancora sapere
            gruppo(L"Checked by IM-LINK");
            static const struct { const wchar_t *nome, *si, *no, *boh, *aiuto; } kLista[4] = {
                { L"adb on this PC", L"found", L"missing", L"checking\u2026", L"Google\u2019s free tool IM-LINK uses to talk to the goggles." },
                { L"Goggles on the cable", L"connected", L"not found", L"not yet", L"The Integra must be on, with its USB-C cable in this PC." },
                { L"IM-TAP on the goggles", L"installed", L"not found", L"not yet", L"The mod you install yourself on the Integra: IM-LINK only checks it is there." },
                { L"Fast USB driver", L"working", L"optional", L"not yet", L"WinUSB, only for video above 25 Mbit/s. Without it the video uses adb. IM-LINK can check it only while IM-TAP is running on the goggles." },
            };
            for (int i = 0; i < 4; i++) {
                const int s = integraControllo(i);
                const COLORREF c = s == 1 ? RGB(0x32, 0xd7, 0x4b) : s == 2 ? (i == 3 ? kGiallo : kRosso) : kSpento;
                const RECT r = { sx, y, sx + interno, y + k(20) };
                zone_.push_back({ kSorgente, testo, r, false, kLista[i].aiuto });
                p.testo({ sx, y, sx + k(18), y + k(20) }, s == 1 ? L"\u2713" : s == 2 ? (i == 3 ? L"!" : L"\u2717") : L"\u2022", 13, FW_BOLD, c, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
                p.testo({ sx + k(24), y, sx + interno, y + k(20) }, kLista[i].nome, 12, FW_NORMAL, s ? kBianco : kSecondario, DT_SINGLELINE | DT_VCENTER);
                p.testo(r, s == 1 ? kLista[i].si : s == 2 ? kLista[i].no : kLista[i].boh, 12, FW_SEMIBOLD, c, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
                y += k(20) + k(3);
            }
            y += k(4);
            if (manca == 1) {
                bloccoAdb();
            } else {
                if (manca == 2) {
                    // passi di Zadig, uno per riga: col mouse sopra c'è il dettaglio
                    gruppo(L"Add the fast USB driver (once per PC)");
                    auto passo = [&](const wchar_t *t, const wchar_t *aiuto) {
                        const RECT r = { sx, y, sx + interno, y + k(18) };
                        zone_.push_back({ kSorgente, testo, r, false, aiuto });
                        p.testo(r, t, 12, FW_NORMAL, kBianco, DT_SINGLELINE | DT_VCENTER);
                        y += k(18) + k(3);
                    };
                    passo(L"1. Turn the O4 off. Goggles on, cable in", L"Leave IM-LINK open on INTEGRA \u00B7 IM-TAP: Windows sees \u201CHaloOS video\u201D only while IM-LINK keeps IM-TAP running.");
                    passo(L"2. Download Zadig and open it:", L"Zadig is a free program that adds the driver. Windows asks for permission: Yes.");
                    riga(kPrendiDriver, L"Download Zadig", L"Opens zadig.akeo.ie in the browser.");
                    passo(L"3. Options \u203A List All Devices", L"In Zadig\u2019s menu at the top. Leave \u201CIgnore Hubs or Composite Parents\u201D ticked.");
                    passo(L"4. In the list choose HaloOS video", L"The USB ID must be 2CA3 0021. Do not touch the other goggles entries: changing their driver breaks adb. Not in the list? Check step 1.");
                    passo(L"5. WinUSB on the right, Install Driver", L"The box to the right of the green arrow must say WinUSB. It can take a few minutes. Then close Zadig.");
                    passo(L"6. Wait for \u201CReady\u201D, then turn on the O4", L"IM-LINK moves to the fast USB by itself. If nothing changes in 30 seconds press Disconnect goggles, wait, then Connect goggles.");
                    y += k(4);
                    riga(kGuida, L"Read the guide (and how to undo it)", L"Opens the Manual: section 13, WinUSB driver.");
                }
                gruppo(L"If the video stops");
                riga(kRegistroApp, L"Open the log", L"What happened, second by second. Send a screenshot of it.");
            }
        }
        if (imp.imtap && !imp.integra) {             // G3: il watchdog IM-TAP di questo PC
            gruppo(L"IM-TAP on this PC");
            // niente spunta (come il Mac): IM-LINK avvia da solo il watchdog IM-TAP installato e lo ferma cambiando sorgente
            {
                const int s = tapG3Stato();
                static const wchar_t *const kDice[8] = { L"Starting\u2026", L"\u2713 IM-TAP is running", L"IM-TAP is not installed on this PC",
                                                         L"\u2713 IM-TAP is already running", L"IM-TAP stopped: open the log", L"adb is missing",
                                                         L"Waiting for the G3 or N3 on the cable", L"Integra on the cable: IM-TAP kept off" };
                p.testo({ sx, y, sx + interno, y + k(20) }, kDice[std::clamp(s, 0, 7)], 12, FW_SEMIBOLD, s == 1 || s == 3 ? RGB(0x32, 0xd7, 0x4b) : s == 0 || s == 6 ? kSecondario : kGiallo, DT_SINGLELINE | DT_VCENTER);
                y += k(20) + k(7);
                if (s == 5) bloccoAdb();
                else if (s == 1 || s == 4) riga(kRegistroApp, L"Open the IM-TAP log", L"What the IM-TAP watchdog is doing.");
            }
        }
        }
        // come IM-LINK Mac (menu e finestra About): solo se l'utente lo preme, niente che si apra da solo
        gruppo(L"Support");
        p.testo({ sx, y, sx + interno, y + k(48) }, L"IM-LINK is free, but new goggles to test cost money. If you like it, you can buy me a coffee.", 12, FW_NORMAL, kSecondario, DT_WORDBREAK);
        y += k(48) + k(4);
        {
            const RECT r = { sx, y, sx + interno, y + k(26) };
            bottone(kSupporto, r, L"", kControllo, FW_NORMAL, L"Opens buymeacoffee.com/imfpv in your browser.");
            p.testoTazza(r, L"Support IM-LINK", 12, FW_NORMAL, kBianco);
        }
        y += k(26) + k(7);
        break;
    case 3:                                          // Record
        gruppo(L"Recording");
        rigaTendina(L"R records", kRegistra, L"What the R key records. Output = the video as set in Image, the same that OBS and "
                                             L"the live stream get.");
        gruppo(L"Replay");
        rigaCasella(kReplay, L"Keep the last 60 s (S saves, M slow-mo)", imp.replay,
                    L"Keeps the last 60 seconds in memory: S saves them, M replays the last seconds in slow motion.");
        bottone(kCartella, { sx, y, sx + k(170), y + k(24) }, L"Open recordings folder", kControllo, FW_NORMAL,
                L"Videos › IM-LINK Win: recordings, replays, clips and reels.");
        y += k(24) + k(7);
        break;
    case 4:                                          // Live
        gruppo(L"Live streaming");
        {
            const int a = k(28), bw = k(110);
            bottone(kVai, { sx, y, sx + bw, y + a }, inDiretta ? L"■ End live" : L"Go live", inDiretta ? kRossoScuro : kControllo, FW_BOLD,
                    L"Go live / end live (L)");
            p.testo({ sx + bw + k(10), y, sx + interno, y + a }, statoDiretta, 12, FW_SEMIBOLD, inOnda ? kRosso : kSecondario,
                    DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            y += a + k(9);
        }
        {
            const int a = k(24), cw = k(92);
            etichettaRiga(L"Service", a, nullptr);
            tendinaIn(kServizio, { sx + etichetta, y, sx + interno - cw - k(6), y + a });
            bottone(kChiave, { sx + interno - cw, y, sx + interno, y + a }, L"Stream key…", kControllo, FW_NORMAL,
                    L"The stream key is kept in Windows Credential Manager, never in a file.");
            y += a + k(7);
        }
        rigaTendina(L"Quality", kQualita, L"Pick about 2/3 of your upload speed.");
        gruppo(L"Audio");
        rigaTendina(L"Microphone", kMic, L"Microphone and music go out only while live.");
        rigaCursore(L"Mic volume", kMicVol, L"%.0f%%", 100);
        rigaTendina(L"Music", kMusica, L"It repeats when it ends.");
        rigaCursore(L"Music volume", kMusicaVol, L"%.0f%%", 100);
        {
            const int a = k(22), m = k(7), cy = y + a / 2;
            etichettaRiga(L"Level", a, nullptr);
            const int x0 = sx + etichetta + m, x1 = sx + interno - k(44) - m;
            p.tondo({ x0, cy - k(4), x1, cy + k(4) }, k(4), kControllo);
            const float v = std::clamp(livello, 0.f, 1.f);
            if (v > 0.005f)
                p.tondo({ x0, cy - k(4), x0 + int(std::lround(v * (x1 - x0))), cy + k(4) }, k(4),
                        v > 0.97f ? kRosso : v > 0.8f ? kGiallo : RGB(0x32, 0xd7, 0x4b));
            y += a + k(7);
        }
        break;
    case 1:                                          // Image
        gruppo(L"Stabilization");
        rigaTendina(L"Mode", kStab, L"Instant adds no delay. Smooth is steadier but reaches OBS up to 0.2 s later.");
        rigaCursore(L"Strength", kIntensita, L"%.0f%%", 100, L"More strength = more crop = bigger shakes corrected.");
        gruppo(L"Lens and framing");
        rigaCasella(kFish, L"Correct the lens (fisheye)", imp.fisheye,
                    L"Straightens fisheye video such as IM-TAP native video. The DJI liveview is already straight: leave it off.");
        rigaCursore(L"Lens FOV", kCampo, L"%.0f°", 1);
        rigaCursore(L"Zoom", kZoom, L"%.2f×", 1);
        rigaTendina(L"Format", kFormato);
        rigaCursore(L"Framing", kInquadra, L"%+.0f%%", 100, L"Moves the crop left or right. Works in 9:16 and 1:1 (or with zoom): "
                    L"in 4:3 and 16:9 there is nothing to move. Center puts it back in the middle.", L"Center", kCentra);
        break;
    case 2:                                          // Color
        gruppo(L"Color");
        rigaCursore(L"Brightness", kLum, L"%+.0f%%", 100);
        rigaCursore(L"Contrast", kCon, L"%.0f%%", 100);
        rigaCursore(L"Saturation", kSat, L"%.0f%%", 100);
        {
            const int a = k(24);
            bottone(kAzzera, { sx + etichetta, y, sx + etichetta + k(104), y + a }, L"Reset color", kControllo, FW_NORMAL);
            y += a + k(7);
        }
        rigaTendina(L"LUT", kLut, L"A 3D LUT (.cube) applied to the output video.");
        rigaCursore(L"Amount", kLutForza, L"%.0f%%", 100);
        gruppo(L"Logo");
        {
            const int a = k(24), cw = k(110);
            casellaIn(kLogo, sx, L"Show logo", imp.logo, sx + cw);
            tendinaIn(kAngolo, { sx + cw, y - (a - k(22)) / 2, sx + interno, y - (a - k(22)) / 2 + a });
            y += k(22) + k(9);
        }
        rigaTendina(L"Image", kLogoImg, L"A PNG with a transparent background works best.");
        {
            const int a = k(24);
            bottone(kLogoScegli, { sx + etichetta, y, sx + interno, y + a }, L"Choose your logo image…", kControllo, FW_NORMAL,
                    L"A PNG with a transparent background works best.");
            y += a + k(7);
        }
        rigaCursore(L"Size", kLogoDim, L"%.0f%%", 100);
        break;
    case kTelefoni: {                                // Phones: QR da inquadrare, il video si apre nel browser del telefono
        gruppo(L"Phones \u00B7 same Wi-Fi");
        rigaCasella(kCondividi, L"Share video to phones", telAcceso,
                    L"Phones on the same Wi-Fi as this PC watch the output video in their browser, no app needed. On the field: turn on "
                    L"your phone\u2019s hotspot and connect the PC and the other phones to it.");
        if (telAcceso && !telIndirizzo.empty()) {
            int lato = 0;
            const std::vector<bool> q = codiceQR(telIndirizzo, lato);
            const int l = std::min(interno, k(220));
            const RECT r = { sx, y, sx + l, y + l };
            p.tondo(r, k(6), kBianco);
            if (lato > 0) {
                const int m = (lato + 8), mod = l / m, x0 = sx + (l - mod * lato) / 2, y0 = y + (l - mod * lato) / 2;
                HBRUSH nero = CreateSolidBrush(RGB(0, 0, 0));
                for (int yy = 0; yy < lato; yy++)
                    for (int xx = 0; xx < lato; xx++)
                        if (q[size_t(yy * lato + xx)]) { RECT c2 = { x0 + xx * mod, y0 + yy * mod, x0 + (xx + 1) * mod, y0 + (yy + 1) * mod }; FillRect(dc, &c2, nero); }
                DeleteObject(nero);
            }
            y += l + k(7);
            p.testo({ sx, y, sx + interno, y + k(18) }, std::wstring(telIndirizzo.begin(), telIndirizzo.end()), 11, FW_NORMAL, kBianco, DT_SINGLELINE | DT_VCENTER);
            y += k(18) + k(5);
        }
        std::wstring st;
        if (!telAcceso) st = L"Off. Turn it on and scan the code with the phone camera.";
        else if (!telErrore.empty()) st = L"Not available: " + std::wstring(telErrore.begin(), telErrore.end()) + L".";
        else if (telIndirizzo.empty()) st = L"Waiting for a network: connect the PC to Wi-Fi or to your phone\u2019s hotspot.";
        else if (telQuanti == 0) st = L"Scan with the phone camera. The phone must be on the same Wi-Fi.";
        else st = telQuanti == 1 ? L"1 phone watching" : std::to_wstring(telQuanti) + L" phones watching";
        const int a = p.altezzaTesto(interno, st, 11) + k(4);
        p.testo({ sx, y, sx + interno, y + a }, st, 11, FW_NORMAL, telAcceso && telQuanti > 0 ? RGB(0x32, 0xd7, 0x4b) : kSecondario, DT_WORDBREAK);
        y += a + k(7);
        if (telAcceso) {                             // come il Mac: il firewall è il motivo più comune se il telefono non apre la pagina
            const std::wstring fw = L"Phones can\u2019t open the page? On first launch click Allow when Windows Firewall asks, or allow "
                                    L"IM-LINK Win through Windows Defender Firewall (Allow an app through firewall). The phone must be on the same Wi-Fi.";
            const int af = p.altezzaTesto(interno, fw, 11) + k(4);
            p.testo({ sx, y, sx + interno, y + af }, fw, 11, FW_NORMAL, kSecondario, DT_WORDBREAK);
            y += af + k(7);
        }
        break;
    }
    default:                                         // Output
        gruppo(L"Window");
        rigaTendina(L"Layout", kFinestra, L"OSD: the video fills the window, data in the corners. Regia: Raw and Output side by "
                                          L"side, replay strip and big buttons.");
        {
            const int a = k(26);
            bottone(kIntero, { sx, y, sx + interno, y + a }, L"Full screen  (F)", kControllo, FW_NORMAL,
                    L"Full screen (F or F11, Esc goes back). The data in the corners hide with O.");
            y += a + k(7);
        }
        gruppo(L"OBS");
        rigaCasella(kObs, L"Send Output to OBS (Spout: \u201cGoggles\u201d)", imp.obs,
                    L"In OBS add a \u201cSpout2 Capture\u201d source and pick \u201cGoggles\u201d. It needs the free Spout2 plugin for OBS (see README).");
        gruppo(L"Second screen");
        rigaTendina(L"Screen", kHdmi, L"Only the clean video goes there, full screen: no panel, no stats. Connect a TV or monitor to the PC first.");
        rigaTendina(L"Shows", kHdmiSorgente);
        break;
    }
    alto_ = y + scorri_ + k(12);
    if (alto_ <= h) scorri_ = 0;
    if (alto_ > h) {                                 // barra di scorrimento sottile, come sul Mac
        const int vis = h - altoSchede, tot = alto_ - altoSchede;
        const int bh = std::max(k(30), vis * vis / std::max(1, tot)), by = altoSchede + (vis - bh) * scorri_ / std::max(1, alto_ - h);
        p.tondo({ w - k(6), by + k(2), w - k(2), by + bh - k(2) }, k(4), RGB(85, 85, 88));
    }
    GdiFlush();
    c.w = wTutto; c.h = h;
    c.px.assign(static_cast<uint32_t *>(px), static_cast<uint32_t *>(px) + size_t(wTutto) * h);
    SelectObject(dc, vecchia);
    DeleteObject(b);
    DeleteDC(dc);
    return c;
}
