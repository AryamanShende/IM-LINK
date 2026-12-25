#include "impostazioni.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cwchar>
#include <map>

namespace {
std::string utf8(const std::wstring &w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(size_t(std::max(n, 1)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, u.data(), n, nullptr, nullptr);
    u.resize(u.size() - 1);
    return u;
}
std::wstring largo(const std::string &u) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, nullptr, 0);
    std::wstring w(size_t(std::max(n, 1)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, w.data(), n);
    w.resize(w.size() - 1);
    return w;
}
double limita(double v, double a, double b) { return std::isfinite(v) ? std::min(b, std::max(a, v)) : a; }
}  // namespace

std::wstring Impostazioni::cartella() {
    PWSTR p = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_CREATE, nullptr, &p))) d = p;
    CoTaskMemFree(p);
    d += L"\\IM-LINK Win";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

Impostazioni Impostazioni::carica() {
    Impostazioni i;
    FILE *f = _wfopen((cartella() + L"\\settings.ini").c_str(), L"rb");
    if (!f) return i;
    std::map<std::string, std::string> v;
    char r[2048];
    while (fgets(r, sizeof r, f)) {
        std::string s(r);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        const size_t e = s.find('=');
        if (e != std::string::npos) v[s.substr(0, e)] = s.substr(e + 1);
    }
    fclose(f);
    auto num = [&](const char *k, double d) { auto x = v.find(k); return x == v.end() ? d : std::atof(x->second.c_str()); };
    auto txt = [&](const char *k) { auto x = v.find(k); return x == v.end() ? std::wstring() : largo(x->second); };
    i.stab = int(limita(num("stab", 0), 0, 2));
    i.intensita = limita(num("intensita", 0.5), 0, 1);
    i.fisheye = num("fisheye", 0) != 0;
    i.campoLente = limita(num("campoLente", 155), 120, 175);
    i.zoom = limita(num("zoom", 1), 1, 2);
    i.formato = int(limita(num("formato", 0), 0, 3));
    i.inquadratura = limita(num("inquadratura", 0), -1, 1);
    i.logo = num("logo", 0) != 0;
    i.logoMio = num("logoMio", 0) != 0;
    i.logoFile = txt("logoFile"); i.logoNome = txt("logoNome");
    i.logoDim = limita(num("logoDim", 1), 0.5, 2);
    i.angoloLogo = int(limita(num("angoloLogo", 1), 0, 3));
    i.luminosita = limita(num("luminosita", 0), -1, 1);
    i.contrasto = limita(num("contrasto", 1), 0, 2);
    i.saturazione = limita(num("saturazione", 1), 0, 2);
    i.lut = txt("lut");
    i.lutForza = limita(num("lutForza", 1), 0, 1);
    i.registra = int(limita(num("registra", 0), 0, 3));
    i.replay = num("replay", 1) != 0;
    i.mostraUscita = num("mostraUscita", 0) != 0;
    i.obs = num("obs", 1) != 0;
    i.hdmiSchermo = txt("hdmiSchermo");
    i.hdmiUscita = num("hdmiUscita", 1) != 0;
    i.imtap = num("imtap", 0) != 0;
    i.imtapIndirizzo = utf8(txt("imtapIndirizzo"));
    if (i.imtapIndirizzo.empty()) i.imtapIndirizzo = "auto";
    i.integra = num("integra", 0) != 0;
    i.tapAiuto = num("tapAiuto", 0) != 0;
    i.autoUsb = num("auto", 0) != 0;     // assente (chi aveva già una scelta): la tiene. Chi installa nuovo parte da Auto
    i.servizio = int(limita(num("servizio", 0), 0, 3));
    i.kbit = int(num("kbit", 6000));
    if (i.kbit != 3000 && i.kbit != 4500 && i.kbit != 6000 && i.kbit != 9000) i.kbit = 6000;
    i.serverMio = txt("serverMio");
    i.mic = txt("mic");
    i.micVol = limita(num("micVol", 1), 0, 2);
    i.musica = txt("musica");
    i.musicaVol = limita(num("musicaVol", 0.3), 0, 1);
    i.pannello = num("pannello", 0) != 0;
    // sezioni come IM-LINK Mac dal 24 dic 2026: 0 Source, 1 Image, 2 Color, 3 Record, 4 Live, 5 Phones, 6 Output. Chi aveva le
    // vecchie schede (0 Source, 1 Record, 2 Live, 3 Image, 4 Output) ritrova la stessa.
    {
        static const int daVecchia[5] = { 0, 3, 4, 1, 6 };
        i.scheda = v.count("sezione") ? int(limita(num("sezione", 0), 0, 6)) : daVecchia[int(limita(num("scheda", 0), 0, 4))];
    }
    i.osd = num("osd", 1) != 0;
    i.finestra = int(limita(num("finestra", 0), 0, 2));
    i.regia = num("regia", 0) != 0;
    i.replaySec = int(num("replaySec", 60));
    if (i.replaySec != 10 && i.replaySec != 20 && i.replaySec != 30) i.replaySec = 60;
    i.slowmoSec = std::round(limita(num("slowmoSec", 10), 2, 30));
    i.slowmo4x = num("slowmo4x", 1) != 0;
    return i;
}

void Impostazioni::salva() const {
    const std::wstring nome = cartella() + L"\\settings.ini";
    FILE *f = _wfopen((nome + L".tmp").c_str(), L"wb");
    if (!f) return;
    fprintf(f, "stab=%d\nintensita=%.4f\nfisheye=%d\ncampoLente=%.0f\nzoom=%.2f\nformato=%d\ninquadratura=%.4f\n",
            stab, intensita, fisheye, campoLente, zoom, formato, inquadratura);
    fprintf(f, "logo=%d\nlogoMio=%d\nlogoFile=%s\nlogoNome=%s\nlogoDim=%.2f\nangoloLogo=%d\n",
            logo, logoMio, utf8(logoFile).c_str(), utf8(logoNome).c_str(), logoDim, angoloLogo);
    fprintf(f, "luminosita=%.2f\ncontrasto=%.2f\nsaturazione=%.2f\nlut=%s\nlutForza=%.4f\n",
            luminosita, contrasto, saturazione, utf8(lut).c_str(), lutForza);
    fprintf(f, "registra=%d\nreplay=%d\nmostraUscita=%d\n", registra, replay, mostraUscita);
    fprintf(f, "obs=%d\nhdmiSchermo=%s\nhdmiUscita=%d\n", obs, utf8(hdmiSchermo).c_str(), hdmiUscita);
    fprintf(f, "imtap=%d\nimtapIndirizzo=%s\n", imtap, imtapIndirizzo.c_str());
    fprintf(f, "integra=%d\n", integra);
    fprintf(f, "tapAiuto=%d\n", tapAiuto);
    fprintf(f, "auto=%d\n", autoUsb);
    fprintf(f, "servizio=%d\nkbit=%d\nserverMio=%s\nmic=%s\nmicVol=%.2f\nmusica=%s\nmusicaVol=%.2f\n", servizio, kbit,
            utf8(serverMio).c_str(), utf8(mic).c_str(), micVol, utf8(musica).c_str(), musicaVol);
    fprintf(f, "pannello=%d\nsezione=%d\nosd=%d\n", pannello, scheda, osd);
    fprintf(f, "finestra=%d\nregia=%d\nreplaySec=%d\nslowmoSec=%g\nslowmo4x=%d\n", finestra, regia, replaySec, slowmoSec, slowmo4x);
    fclose(f);
    MoveFileExW((nome + L".tmp").c_str(), nome.c_str(), MOVEFILE_REPLACE_EXISTING);   // mai un file a metà
}
