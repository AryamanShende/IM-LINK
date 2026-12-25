// Sorgente DJI Goggles Integra (privata, flag INTEGRA): porta di mac/app/SorgenteIntegra.swift (20–21 dic 2026).
// Video dell'Integra con la mod IM-TAP già installata dall'utente (root), sul cavo USB-C. Il firmware non si tocca.
//
// Due strade, scelte da sole:
// 1. USB veloce: IM-TAP (dump_ffs) espone l'interfaccia USB "HaloOS video", classe ff/48/4f, un endpoint bulk IN
//    (visto come 0x81 e 0x87: si legge dai descrittori). Porta il dump del decoder così com'è (Annex-B), oppure con
//    le intestazioni "H26S" di HaloOS se i primi 4 byte sono quelli. Sul Mac 223 Mbit/s. Su Windows serve il driver
//    WinUSB su quell'interfaccia: se manca si usa adb e lo si dice (l'app non installa né cambia driver).
//    L'interfaccia compare solo con IM-TAP avviato: lo avvia IM-LINK, se è installato e non gira già, e lo ferma
//    quando si cambia sorgente o si chiude l'app (solo se l'ha avviato lei). Dal Mac, 21 dic 2026.
// 2. adb: IM-LINK crea /blackbox/codec_debug_hub/enable_dump, legge il dump più recente con "adb exec-out"
//    e lo cancella quando si cambia sorgente o si chiude l'app. adb arriva a ~20–25 Mbit/s. Intanto riprova l'USB
//    veloce ogni 3 s.
// Comandi adb, script e parametri copiati dal Mac (che li ha presi dal progetto IM-TAP): niente di inventato.
// Il flusso ha un solo fotogramma chiave all'inizio di ogni dump, poi solo P (intra refresh): i dati in coda non si
// buttano mai (maiSaltare_), e l'immagine resta nascosta ~1,5 s mentre si ricostruisce.
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <usb.h>
#include <objbase.h>
#include <urlmon.h>
#include <shlwapi.h>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "avvisi.h"
#include "impostazioni.h"
#include "ricevitore.h"
#include "tempo.h"
#include "versione.h"

namespace {

constexpr double kRicostruzione = 1.5;          // s: refresh a strisce del flusso (~1,3 s), con margine
const char kCartella[] = "/blackbox/codec_debug_hub";
const std::string kDump = std::string(kCartella) + "/vc8000d_*/dump_*/stream_*.bin";
/// Il flag vero sta in RAM (enable_dump è un collegamento, come fa IM-TAP): se i goggles si spengono senza stop,
/// al riavvio il dump resta spento e non riempie /blackbox (21 dic 2026).
const char kFlagInRam[] = "/tmp/imtap_enable_dump";
/// USB veloce IM-TAP: script già installati dall'utente sui goggles, solo da avviare e fermare.
const std::string kImtapScript = "/data/local/tmp/imtap_fastusb.sh";
const std::string kImtapPermissive = "/blackbox/halo/imtap_permissive.sh";
/// Staccato dalla shell adb (fuori dal cgroup per-shell + setsid), come indicato da IM-TAP.
const std::string kImtapStop = "echo $$ > /acct/uid_0/cgroup.procs 2>/dev/null; setsid nohup sh " + kImtapScript + " stop </dev/null >/dev/null 2>&1 & sleep 1";
/// SPS/PPS H.264 1440x1080 di riserva (se non si riescono a leggere dall'inizio del dump): dal Mac.
const std::vector<uint8_t> kParametri = { 0, 0, 0, 1, 0x67, 0x64, 0x00, 0x32, 0xac, 0x4d, 0x00, 0xb4, 0x04, 0x4f, 0xcb, 0x35, 0x01, 0x01, 0x01, 0x40,
                                          0x00, 0x00, 0x03, 0x00, 0x40, 0x00, 0x00, 0x1e, 0x03, 0xc7, 0x0c, 0xa8,
                                          0, 0, 0, 1, 0x68, 0xee, 0x3c, 0xb0 };
/// Lettura a blocchi ogni 50 ms (come dump_poll.sh di IM-TAP); a ogni nuovo link della O4 passa al dump nuovo.
/// Etichetta IMLINK_INTEGRA: così si chiudono solo i lettori di IM-LINK.
const std::string kScript =
    "IMLINK_INTEGRA=1; G='" + kDump + "'; P=$(ls -t $G 2>/dev/null | head -1); off=$(stat -c %s \"$P\" 2>/dev/null || echo 0); [ \"$off\" -lt 1048576 ] && off=0; "
    "while true; do N=$(ls -t $G 2>/dev/null | head -1); if [ -n \"$N\" ] && [ \"$N\" != \"$P\" ]; then P=$N; off=0; fi; "
    "sz=$(stat -c %s \"$P\" 2>/dev/null || echo 0); "
    "if [ \"$sz\" -gt \"$off\" ]; then dd if=\"$P\" bs=1048576 skip=$((off / 1048576)) 2>/dev/null | tail -c +$((off % 1048576 + 1)) 2>/dev/null | head -c $((sz - off)) 2>/dev/null; off=$sz; fi; "
    "sleep 0.05; done";

/// Anche in %APPDATA%\\IM-LINK Win\\integra.log (pulsante "Open the log"): su Windows stderr non si vede, e senza non si
/// capisce perché il video si è fermato. Niente password né dati personali; si ricomincia a ogni avvio dell'app.
void registro(const std::string &s) {
    fprintf(stderr, "INTEGRA: %s\n", s.c_str());
    static std::mutex m;
    std::lock_guard<std::mutex> l(m);
    static FILE *f = nullptr;
    static bool provato = false;
    if (!provato) {
        provato = true;
        f = _wfopen((Impostazioni::cartella() + L"\\integra.log").c_str(), L"wb");
        if (f) fprintf(f, "IM-LINK Win " IML_VERSIONE " build " IML_BUILD "\r\n");
    }
    if (!f || ftell(f) > (4 << 20)) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d %s\r\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, s.c_str());
    fflush(f);
}

/// Un argomento sulla riga di comando di Windows (regole di CommandLineToArgvW).
std::wstring argomento(const std::string &u) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), int(u.size()), nullptr, 0);
    std::wstring s(size_t(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u.c_str(), int(u.size()), s.data(), n);
    std::wstring r = L"\"";
    size_t bs = 0;
    for (wchar_t c : s) {
        if (c == L'\\') { bs++; continue; }
        if (c == L'"') { r.append(bs * 2 + 1, L'\\'); r += c; bs = 0; continue; }
        r.append(bs, L'\\'); bs = 0;
        r += c;
    }
    r.append(bs * 2, L'\\');
    return r + L"\"";
}

/// adb avviato con l'uscita in una pipe. Solo le maniglie di questo processo vengono ereditate.
struct Processo {
    HANDLE proc = nullptr, out = nullptr;
    bool avvia(const std::wstring &adb, const std::vector<std::string> &arg, bool conErrori) {
        if (adbFinito()) return false;
        SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE };
        HANDLE w = nullptr;
        if (!CreatePipe(&out, &w, &sa, 1 << 20)) return false;
        SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        std::wstring riga = L"\"" + adb + L"\"";
        for (const std::string &a : arg) riga += L" " + argomento(a);
        HANDLE lista[2] = { w, nul };
        SIZE_T dim = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &dim);
        std::vector<uint8_t> mem(dim);
        auto *attr = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(mem.data());
        bool ok = InitializeProcThreadAttributeList(attr, 1, 0, &dim) &&
                  UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, lista, sizeof lista, nullptr, nullptr);
        STARTUPINFOEXW si = {};
        si.StartupInfo.cb = sizeof si;
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = nul;
        si.StartupInfo.hStdOutput = w;
        si.StartupInfo.hStdError = conErrori ? w : nul;
        si.lpAttributeList = attr;
        PROCESS_INFORMATION pi = {};
        ok = ok && CreateProcessW(nullptr, riga.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                  nullptr, cartellaNeutra(), &si.StartupInfo, &pi);
        if (attr && dim) DeleteProcThreadAttributeList(attr);
        CloseHandle(w);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        if (!ok) { CloseHandle(out); out = nullptr; return false; }
        CloseHandle(pi.hThread);
        proc = pi.hProcess;
        return true;
    }
    void ferma() {
        if (proc) { TerminateProcess(proc, 1); WaitForSingleObject(proc, 2000); CloseHandle(proc); proc = nullptr; }
        if (out) { CloseHandle(out); out = nullptr; }
    }
};

/// adb con un tempo massimo; ridà quello che stampa.
std::string esegui(const std::wstring &adb, const std::vector<std::string> &arg, double secondi, bool conErrori = true) {
    Processo p;
    if (!p.avvia(adb, arg, conErrori)) return {};
    std::string r;
    const double fine = adesso() + secondi;
    char b[65536];
    for (;;) {
        DWORD c = 0, n = 0;
        if (PeekNamedPipe(p.out, nullptr, 0, nullptr, &c, nullptr) && c > 0) {
            if (ReadFile(p.out, b, std::min<DWORD>(c, sizeof b), &n, nullptr) && n > 0) r.append(b, n);
            continue;
        }
        if (WaitForSingleObject(p.proc, 20) == WAIT_OBJECT_0) {      // finito: si legge il resto
            while (PeekNamedPipe(p.out, nullptr, 0, nullptr, &c, nullptr) && c > 0 &&
                   ReadFile(p.out, b, std::min<DWORD>(c, sizeof b), &n, nullptr) && n > 0) r.append(b, n);
            break;
        }
        if (adesso() > fine) break;
    }
    p.ferma();
    return r;
}

std::string pulito(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == '\n' || s[i] == '\r' || s[i] == ' ')) i++;
    return s.substr(i);
}

std::mutex g_mAcceso;
std::wstring g_acceso;          // adb che ha acceso il flag del dump (vuoto = spento)
std::wstring g_imtapNostro;     // adb che ha avviato IM-TAP (vuoto = non l'abbiamo avviato noi)
bool g_registrato = false;
bool g_uscita = false;          // l'app si chiude: non si accende più niente sui goggles

// Avvisi sopra il video. Il controllo dura qualche secondo in un altro thread: se intanto si è passati da adb all'USB
// veloce (o a un'altra sorgente) il suo avviso è vecchio e non va mostrato, e quello già a video va tolto.
std::mutex g_mAvviso;
int g_turno = 0;
std::wstring g_avviso;
int turnoAvviso() { std::lock_guard<std::mutex> l(g_mAvviso); return g_turno; }
void avvisoIntegra(const std::wstring &t, double secondi, int turno) {
    std::lock_guard<std::mutex> l(g_mAvviso);
    if (turno != g_turno) return;
    g_avviso = t;
    avviso(t, secondi);
}
void azzeraAvviso() {
    std::lock_guard<std::mutex> l(g_mAvviso);
    g_turno++;
    if (!g_avviso.empty()) togliAvviso(g_avviso);        // solo il nostro: gli altri messaggi restano
    g_avviso.clear();
}

}  // namespace

void registroIntegra(const std::string &s) { registro(s); }

std::wstring adbRicordato() { return Impostazioni::cartella() + L"\\adb"; }
namespace {
/// Copia adb (e le sue due DLL) in %APPDATA%\\IM-LINK Win\\adb: ogni build nuova sta in una cartella nuova, e senza questo
/// andrebbe ricopiato ogni volta. Prima le DLL, per ultimo adb.exe: se c'è lui, c'è tutto.
void ricordaAdb(const std::wstring &exe) {
    const std::wstring da = exe.substr(0, exe.rfind(L'\\') + 1), a = adbRicordato() + L"\\";
    if (GetFileAttributesW((a + L"adb.exe").c_str()) != INVALID_FILE_ATTRIBUTES) return;
    CreateDirectoryW(adbRicordato().c_str(), nullptr);
    for (const wchar_t *f : { L"AdbWinApi.dll", L"AdbWinUsbApi.dll", L"adb.exe" })
        if (!CopyFileW((da + f).c_str(), (a + f).c_str(), FALSE)) { registro("adb non ricordato: copia non riuscita"); return; }
    registro("adb ricordato per le prossime build");
}
std::atomic<int> g_manca{ 0 };
enum Cosa { cAdb, cGoggles, cImtap, cDriver };
std::atomic<int> g_ctrl[4];                     // 0 da controllare, 1 c'è, 2 manca
}  // namespace

int integraManca() { return g_manca; }
int integraControllo(int c) { return g_ctrl[std::clamp(c, 0, 3)]; }

/// Lo zip di Google si apre con tar.exe di Windows (c'è da Windows 10 1803), solo i tre file che servono.
std::wstring installaAdb(const std::wstring &file) {
    const size_t b = file.rfind(L'\\'), p = file.rfind(L'.');
    if (b == std::wstring::npos || p == std::wstring::npos) return L"Choose the zip you downloaded from Google.";
    std::wstring exe = file;
    if (_wcsicmp(file.c_str() + p, L".zip") == 0) {
        const std::wstring d = adbRicordato() + L"-zip";
        CreateDirectoryW(d.c_str(), nullptr);
        exe = d + L"\\adb.exe";
        DeleteFileW(exe.c_str());
        wchar_t s[MAX_PATH] = {};
        GetSystemDirectoryW(s, MAX_PATH);
        const std::wstring tar = std::wstring(s) + L"\\tar.exe";
        std::wstring riga = L"\"" + tar + L"\" -xf \"" + file + L"\" -C \"" + d + L"\" --strip-components 1 platform-tools/adb.exe platform-tools/AdbWinApi.dll platform-tools/AdbWinUsbApi.dll";
        STARTUPINFOW si = { sizeof si };
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessW(tar.c_str(), riga.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
            return L"Windows can't open the zip by itself here. Right-click it, Extract all, then choose adb.exe inside the platform-tools folder.";
        if (WaitForSingleObject(pi.hProcess, 20000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return L"This is not the Google platform-tools zip for Windows. Press 1 and download it again.";
    }
    ricordaAdb(exe);
    // anche nella cartella di IM-LINK, dove l'utente se lo aspetta (chiesto da Ivan). Se non si può scrivere basta l'altra.
    wchar_t io[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, io, MAX_PATH)) {
        std::wstring d(io);
        d.resize(d.rfind(L'\\') + 1);
        d += L"platform-tools";
        CreateDirectoryW(d.c_str(), nullptr);
        for (const wchar_t *f : { L"\\AdbWinApi.dll", L"\\AdbWinUsbApi.dll", L"\\adb.exe" }) CopyFileW((adbRicordato() + f).c_str(), (d + f).c_str(), TRUE);
    }
    if (GetFileAttributesW((adbRicordato() + L"\\adb.exe").c_str()) == INVALID_FILE_ATTRIBUTES)
        return L"adb.exe needs AdbWinApi.dll and AdbWinUsbApi.dll next to it. Choose the zip from Google instead.";
    return L"";
}
/// Zip ufficiale di Google (8 MB, HTTPS). Non sta nello zip di IM-LINK perché la licenza di Google non lo permette:
/// lo scarica l'utente, dal suo PC, con un tasto.
namespace { std::atomic<int> g_scarico{ 0 }; }
int scaricoAdb() { return g_scarico; }
void scaricaAdb() {
    if (g_scarico.exchange(1) == 1) return;
    registro("adb: scarico da dl.google.com");
    std::thread([] {
        const std::wstring z = adbRicordato() + L"-google.zip";
        DeleteFileW(z.c_str());
        const HRESULT h = URLDownloadToFileW(nullptr, L"https://dl.google.com/android/repository/platform-tools-latest-windows.zip", z.c_str(), 0, nullptr);
        int esito = 0;
        if (FAILED(h)) { char t[64]; snprintf(t, sizeof t, "adb: scaricamento non riuscito (%08lx)", (unsigned long)h); registro(t); esito = 2; }
        else if (const std::wstring e = installaAdb(z); !e.empty()) { registro("adb: zip scaricato ma non installato"); esito = 3; }
        DeleteFileW(z.c_str());
        g_scarico = esito;
    }).detach();
}
namespace { std::atomic<bool> g_scollegata{ false }; }
bool integraScollegata() { return g_scollegata; }
void integraScollega(bool si) { g_scollegata = si; }

namespace {
/// Goggles sul cavo, dall'ID USB che vede Windows (vale con qualsiasi driver e anche con adb acceso, quando l'interfaccia
/// DUML sparisce): somma di 1 = G3 (2ca3:0020; gli N3 dovrebbero avere lo stesso ID) e 2 = Integra (2ca3:0021).
/// Il seriale adb non basta a distinguerli: comincia uguale.
int gogglesUsb() {
    const HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return 0;
    int r = 0;
    SP_DEVINFO_DATA d = { sizeof d };
    for (DWORD i = 0; r != 3 && SetupDiEnumDeviceInfo(set, i, &d); i++) {
        wchar_t id[512] = {};
        if (!SetupDiGetDeviceInstanceIdW(set, &d, id, 511, nullptr)) continue;
        if (StrStrIW(id, L"VID_2CA3&PID_0021")) r |= 2;
        else if (StrStrIW(id, L"VID_2CA3&PID_0020")) r |= 1;
    }
    SetupDiDestroyDeviceInfoList(set);
    return r;
}

/// INTEGRA scelta ma sul cavo ci sono i G3 (da soli o insieme all'Integra): il motivo, se no "". Come sul Mac (1942):
/// i G3 hanno la stessa cartella dei dump, quindi il flag riempirebbe la loro memoria e pulisci() cancellerebbe cose loro.
std::string gogglesSbagliati() {
    const int u = gogglesUsb();
    if (u == 3) return "INTEGRA: two goggles are connected. Unplug the ones you are not using.";
    if (u == 1) return "INTEGRA: the goggles on the cable are not an Integra. Choose the G3 / N3 IM-TAP source, or plug in the Integra.";
    return {};
}

}  // namespace

/// Chiudendo IM-LINK il flag si spegne (altrimenti il dump riempirebbe /blackbox) e IM-TAP si ferma, se l'abbiamo
/// avviato noi. main lo chiama prima di ExitProcess.
void spegniIntegraAllUscita() {
    std::wstring a, tap;
    { std::lock_guard<std::mutex> l(g_mAcceso); g_uscita = true; a.swap(g_acceso); tap.swap(g_imtapNostro); }
    if (a.empty()) a = tap;
    if (a.empty() || !gogglesSbagliati().empty()) return;
    esegui(a, { "shell", "pkill -f 'IMLINK_[I]NTEGRA' 2>/dev/null; rm -f " + std::string(kCartella) + "/enable_dump" +
                         (tap.empty() ? std::string() : "; " + kImtapStop) }, 4);
    registro(tap.empty() ? "flag del dump spento (uscita)" : "flag del dump spento, USB veloce IM-TAP fermata (uscita)");
}

/// Comandi adb per l'Integra (gli stessi del Mac).
class AdbIntegra {
public:
    explicit AdbIntegra(std::wstring a) : adb(std::move(a)) {}
    const std::wstring adb;

    /// Nessun comando parte se sul cavo ci sono i G3, anche se sono stati collegati a lettura già avviata.
    std::string sh(const std::string &cmd, double secondi = 6) const {
        if (gogglesUsb() & 1) return {};
        return pulito(esegui(adb, { "shell", cmd }, secondi));
    }

    /// true se i goggles rispondono (adb senza goggles stampa un errore, che non va preso per una risposta).
    bool risponde() const { return sh("echo IMLINK_OK") == "IMLINK_OK"; }

    /// Cancella le cartelle di dump chiuse (vc8000d_*, E3T_VENC_*): quelle che in 2 s non crescono.
    /// Mai quella in scrittura (IM-TAP ha visto che cancellarla blocca il dump). Scelta di Ivan, 20 dic 2026.
    /// Si confronta anche la dimensione scritta, non solo lo spazio occupato: dump_ffs libera i pezzi già mandati
    /// (PUNCH_HOLE), quindi lo spazio del dump in uso resta quasi fermo e sembrerebbe chiuso (21 dic 2026).
    void pulisci() const {
        const std::string d = kCartella;
        const std::string r = sh("m() { echo \"$(du -sk \"$1\" | cut -f1)$(stat -c _%s \"$1\"/* \"$1\"/*/* 2>/dev/null | tr -d '\\n')\"; }; "
                                 "P=''; for d in " + d + "/vc8000d_* " + d + "/E3T_VENC_*; do [ -d \"$d\" ] && P=\"$P $d:$(m \"$d\")\"; done; sleep 2; n=0; "
                                 "for x in $P; do d=${x%:*}; s=${x##*:}; [ \"$(m \"$d\")\" = \"$s\" ] && rm -rf \"$d\" && n=$((n + 1)); done; echo \"cancellate $n\"", 30);
        registro("dump vecchi: " + r);
    }
    /// Crea il flag del dump; "" se va, altrimenti il motivo.
    std::string accendi() const {
        if (const std::string e = gogglesSbagliati(); !e.empty()) {
            g_ctrl[cGoggles] = 2;
            g_ctrl[cImtap] = 0;
            return e;
        }
        sh("true");                                  // la prima chiamata può solo avviare il server adb
        // Dopo un riavvio i goggles sono in SELinux enforcing: il flag darebbe "Permission denied" (visto sul Mac, 21 dic
        // 2026). Lo script di IM-TAP va quindi lanciato prima del flag, non solo in imtapAvvia().
        sh("[ -f " + kImtapPermissive + " ] && sh " + kImtapPermissive + "; true");
        const std::string r = sh(std::string("[ -d ") + kCartella + " ] || echo nodir; ln -sf " + kFlagInRam + " " + kCartella + "/enable_dump 2>/dev/null && touch " + kFlagInRam + " && echo ok || echo negato");
        if (r.find("ok") != std::string::npos) {
            registro("flag del dump acceso");
            g_ctrl[cGoggles] = 1;
            g_ctrl[cImtap] = imtapInstallato() ? 1 : 2;
            std::lock_guard<std::mutex> l(g_mAcceso);
            g_acceso = adb;
            if (!g_registrato) { g_registrato = true; std::atexit(spegniIntegraAllUscita); }
            return {};
        }
        // anche gli errori di adb stesso vogliono dire goggles non collegati, non root mancante
        auto dice = [&](const char *t) { return r.find(t) != std::string::npos; };
        g_ctrl[cGoggles] = 2;
        g_ctrl[cImtap] = 0;                          // senza risposta non si sa
        if (dice("more than one device")) return "INTEGRA: more than one adb device on this PC. Leave only the Integra plugged in (unplug phones and other goggles).";
        if (r.empty() || dice("no devices") || dice("offline") || dice("not found") || dice("unauthorized") || dice("error: closed") || dice("cannot connect"))
            return "INTEGRA: the goggles don't answer on adb. Check that they are on and the USB-C cable is in the PC.";
        g_ctrl[cGoggles] = 1;                        // hanno risposto: è il resto che manca
        g_ctrl[cImtap] = imtapInstallato() ? 1 : 2;
        if (r.find("nodir") != std::string::npos) return "INTEGRA: these goggles have no video dump folder (are they an Integra with IM-TAP?).";
        return "INTEGRA: can't turn on the video dump (IM-TAP root needed).";
    }
    // USB veloce IM-TAP avviata dal PC (21 dic 2026, comandi del Mac, d'accordo con IM-TAP): sui goggles non parte
    // niente da solo, e niente viene installato.
    bool imtapInstallato() const { return sh("[ -f " + kImtapScript + " ] && echo si") == "si"; }
    /// true se dump_ffs gira già (avviato prima: non si rilancia). Solo un numero vale: adb può stampare errori.
    bool imtapAttivo() const {
        const std::string r = sh("pidof dump_ffs");
        return !r.empty() && r.find_first_not_of("0123456789 ") == std::string::npos;
    }
    /// Avvia la USB veloce IM-TAP. I goggles ricollegano la USB (adb sparisce per qualche secondo).
    void imtapAvvia() const {
        { std::lock_guard<std::mutex> l(g_mAcceso); if (g_uscita) return; g_imtapNostro = adb; }
        sh("[ -f " + kImtapPermissive + " ] && sh " + kImtapPermissive + "; echo $$ > /acct/uid_0/cgroup.procs 2>/dev/null; "
           "setsid nohup sh " + kImtapScript + " </dev/null >/dev/null 2>&1 & sleep 1", 8);
        registro("USB veloce IM-TAP avviata");
    }
    /// Ferma la USB veloce IM-TAP (solo se l'ha avviata IM-LINK): i goggles tornano HaloOS di serie.
    /// Se ora non rispondono (cavo staccato) resta "nostra": si ferma la prossima volta, o chiudendo l'app.
    void imtapFerma() const {
        { std::lock_guard<std::mutex> l(g_mAcceso); if (g_imtapNostro.empty()) return; }
        if (!risponde()) { registro("USB veloce IM-TAP: i goggles non rispondono, la fermo dopo"); return; }
        { std::lock_guard<std::mutex> l(g_mAcceso); if (g_imtapNostro.empty()) return; g_imtapNostro.clear(); }
        sh(kImtapStop, 8);
        registro("USB veloce IM-TAP fermata");
    }
    /// Chiude i lettori di IM-LINK rimasti sui goggles (adb exec-out non li ferma quando il PC chiude la lettura).
    void chiudiLettori() const { sh("pkill -f 'IMLINK_[I]NTEGRA' 2>/dev/null; true"); }
    void spegni() const {
        chiudiLettori();
        sh(std::string("rm -f ") + kCartella + "/enable_dump");
        registro("flag del dump spento");
        std::lock_guard<std::mutex> l(g_mAcceso);
        g_acceso.clear();
    }
    /// Parametri (H.264: SPS/PPS; H.265: VPS/SPS/PPS) dall'inizio del dump. Vuoto = non letti.
    std::vector<uint8_t> intestazione(const std::string &f, bool &hevc) const {
        const std::string s = esegui(adb, { "exec-out", "head -c 65536 '" + f + "'" }, 8, false);
        const std::vector<uint8_t> d(s.begin(), s.end());
        std::vector<size_t> inizi;
        for (size_t i = 0; i + 3 < d.size();) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) { inizi.push_back(i + 3); i += 3; } else i++;
        }
        std::vector<uint8_t> out;
        if (inizi.empty()) return out;
        hevc = d[inizi[0]] == 0x40;                  // H.265 VPS; H.264 comincia con l'SPS 0x67
        for (size_t k = 0; k < inizi.size(); k++) {
            const size_t s0 = inizi[k];
            const int t = hevc ? (d[s0] >> 1) & 0x3f : d[s0] & 0x1f;
            const bool par = hevc ? (t >= 32 && t <= 34) : (t == 7 || t == 8);
            if (!par) { if (out.empty()) continue; break; }
            size_t fine = k + 1 < inizi.size() ? inizi[k + 1] - 3 : d.size();
            if (fine > s0 && d[fine - 1] == 0) fine--;   // start code a 4 byte
            out.insert(out.end(), { 0, 0, 0, 1 });
            out.insert(out.end(), d.begin() + ptrdiff_t(s0), d.begin() + ptrdiff_t(fine));
        }
        return out;
    }
    std::string ultimo() const {
        const std::string r = sh("ls -t " + kDump + " 2>/dev/null | head -1");
        return r.substr(0, r.find_first_of("\r\n"));
    }
    /// Quanto cresce il dump (Mbit/s) in 2 s: oltre ~30 adb non ce la fa e il ritardo aumenta.
    int crescita() const {
        return atoi(sh("F=$(ls -t " + kDump + " 2>/dev/null | head -1); a=$(stat -c %s \"$F\"); sleep 2; b=$(stat -c %s \"$F\"); echo $(( (b - a) * 4 / 1000000 ))", 8).c_str());
    }
    /// Il video si è fermato: com'erano i goggles in quel momento (sola lettura), per il registro.
    void fotografa(const std::string &perche) const {
        std::string r = sh("F=$(ls -t " + kDump + " 2>/dev/null | head -1); a=$(stat -c %s \"$F\"); sleep 1; b=$(stat -c %s \"$F\"); echo \"dump $F $a $b\"; "
                           "echo \"dump_ffs $(pidof dump_ffs) flag $(ls /tmp/imtap_enable_dump " + std::string(kCartella) + "/enable_dump 2>/dev/null | tr '\\n' ' ')\"; "
                           "echo \"udc $(cat /sys/class/udc/*/state)\"; echo \"acceso da $(cut -d' ' -f1 /proc/uptime) s\"; df -k /blackbox | tail -1", 6);
        for (char &c : r) if (c == '\r' || c == '\n') c = '|';
        registro(perche + ": " + (r.empty() ? "i goggles non rispondono su adb" : r));
    }
    /// MB liberi in /blackbox (-1 se non si sa).
    int liberi() const {
        const std::string r = sh("df -k /blackbox 2>/dev/null | tail -1");     // toybox: niente -m
        std::vector<std::string> c;
        for (size_t i = 0; i < r.size();) {
            while (i < r.size() && r[i] == ' ') i++;
            const size_t j = r.find(' ', i);
            if (i < r.size()) c.push_back(r.substr(i, j == std::string::npos ? std::string::npos : j - i));
            i = j == std::string::npos ? r.size() : j;
        }
        if (c.size() < 4 || c[3].empty() || c[3].find_first_not_of("0123456789") != std::string::npos) return -1;
        return atoi(c[3].c_str()) / 1024;
    }
};

namespace {

/// Controllo ogni 15 s: cartelle chiuse via, spazio libero, bitrate troppo alto per adb.
void controlla(const AdbIntegra &adb, bool conAdb, int turno) {
    adb.pulisci();
    const int mb = adb.liberi(), mbit = conAdb ? adb.crescita() : 0;
    registro("controllo: liberi " + std::to_string(mb) + " MB" + (conAdb ? ", dump " + std::to_string(mbit) + " Mbit/s" : ""));
    std::wstring a;
    if (mbit > 28) a = L"O4 SENDING " + std::to_wstring(mbit) + L" Mbit/s: adb carries ~25. Set the bitrate to 25 Mbps or the delay grows.";
    if (mb >= 0 && mb < 400) a = L"ONLY " + std::to_wstring(mb) + L" MB LEFT ON THE GOGGLES: restart them soon.";
    if (!a.empty()) avvisoIntegra(a, 16, turno);
}

// --- USB veloce (WinUSB)

/// Intestazioni "H26S" di HaloOS: 12 byte little-endian (magic, lunghezza, numero) davanti a ogni fotogramma.
constexpr uint32_t kMagic = 0x53363248;
constexpr size_t kMaxFotogramma = 8 << 20;
/// SPS/PPS dell'encoder HaloOS (dalla web app HaloOS 0.1.6, come mac/app/SorgenteHalo.swift): davanti a un IDR senza SPS.
const std::vector<uint8_t> kParametriHalo = { 0, 0, 0, 1, 0x67, 0x64, 0x00, 0x34, 0xac, 0x4d, 0x00, 0xf0, 0x04, 0x4f, 0xcb, 0x35, 0x01, 0x01, 0x01,
                                              0x40, 0x00, 0x00, 0xfa, 0x00, 0x00, 0x61, 0xa8, 0x03, 0xc7, 0x0c, 0xa8, 0x00,
                                              0, 0, 0, 1, 0x68, 0xee, 0x3c, 0xb0, 0x00 };

uint32_t u32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

/// Toglie le intestazioni "H26S" e ridà i fotogrammi interi (come DeframerHalo del Mac).
struct DeframerHalo {
    std::vector<uint8_t> acc;
    size_t pos = 0;
    std::vector<std::vector<uint8_t>> aggiungi(const uint8_t *p, size_t n) {
        if (pos > 0 && (pos > (1u << 20) || pos == acc.size())) { acc.erase(acc.begin(), acc.begin() + ptrdiff_t(pos)); pos = 0; }
        acc.insert(acc.end(), p, p + n);
        std::vector<std::vector<uint8_t>> fuori;
        while (acc.size() - pos >= 12) {
            if (u32(&acc[pos]) != kMagic) {                    // fuori passo: si cerca il prossimo "H26S"
                size_t i = pos + 1;
                while (i + 4 <= acc.size() && u32(&acc[i]) != kMagic) i++;
                pos = std::max(pos + 1, std::min(i, acc.size() - 3));
                continue;
            }
            const size_t l = u32(&acc[pos + 4]);
            if (l > kMaxFotogramma) { pos += 4; continue; }
            if (acc.size() - pos < 12 + l) break;
            fuori.push_back(sistema(&acc[pos + 12], l));
            pos += 12 + l;
        }
        return fuori;
    }
    /// Toglie l'AUD finale e mette SPS/PPS davanti a un IDR che non li ha.
    static std::vector<uint8_t> sistema(const uint8_t *f, size_t n) {
        std::vector<uint8_t> d(f, f + n);
        if (n >= 6 && !d[n - 6] && !d[n - 5] && !d[n - 4] && d[n - 3] == 1 && (d[n - 2] & 0x1f) == 9) d.resize(n - 6);
        bool sps = false, idr = false;
        for (size_t i = 0; i + 3 < d.size();) {
            if (!d[i] && !d[i + 1] && d[i + 2] == 1) {
                const int t = d[i + 3] & 0x1f;
                if (t == 7) sps = true;
                if (t == 5) { idr = true; break; }
                if (t == 1) break;
                i += 3;
            } else i++;
        }
        if (idr && !sps) d.insert(d.begin(), kParametriHalo.begin(), kParametriHalo.end());
        return d;
    }
};

std::wstring proprieta(HDEVINFO set, SP_DEVINFO_DATA &d, DWORD p) {
    wchar_t b[2048] = {};
    if (!SetupDiGetDeviceRegistryPropertyW(set, &d, p, nullptr, reinterpret_cast<BYTE *>(b), sizeof b - sizeof(wchar_t) * 2, nullptr)) return {};
    std::wstring r;                                      // REG_MULTI_SZ: le voci separate da '|'
    for (const wchar_t *x = b; *x; x += wcslen(x) + 1) { if (!r.empty()) r += L'|'; r += x; }
    for (wchar_t &c : r) c = wchar_t(towupper(c));
    return r;
}

/// Interfaccia "HaloOS video" aperta con WinUSB e il suo endpoint bulk IN.
class LettoreUsb {
public:
    int numero = -1;
    ~LettoreUsb() { chiudi(); }
    /// Cerca l'interfaccia per classe (VID 2CA3, ff/48/4f), non per numero. false + motivo se non si può.
    bool apri(std::string &perche) {
        HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (set == INVALID_HANDLE_VALUE) { perche = "USB non disponibile"; return false; }
        perche = "nessuna interfaccia HaloOS video";
        std::vector<GUID> guid;
        SP_DEVINFO_DATA d = { sizeof d };
        for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
            if (proprieta(set, d, SPDRP_HARDWAREID).find(L"VID_2CA3") == std::wstring::npos) continue;
            if (proprieta(set, d, SPDRP_COMPATIBLEIDS).find(L"CLASS_FF&SUBCLASS_48&PROT_4F") == std::wstring::npos) continue;
            if (proprieta(set, d, SPDRP_SERVICE) != L"WINUSB") { perche = "interfaccia HaloOS video senza driver WinUSB"; senzaDriver = true; continue; }
            HKEY k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
            if (k == INVALID_HANDLE_VALUE) continue;
            wchar_t v[1024] = {};
            DWORD n = sizeof v - sizeof(wchar_t) * 2;
            if (RegQueryValueExW(k, L"DeviceInterfaceGUIDs", nullptr, nullptr, reinterpret_cast<BYTE *>(v), &n) != ERROR_SUCCESS) {
                n = sizeof v - sizeof(wchar_t) * 2;
                RegQueryValueExW(k, L"DeviceInterfaceGUID", nullptr, nullptr, reinterpret_cast<BYTE *>(v), &n);
            }
            RegCloseKey(k);
            for (const wchar_t *x = v; *x; x += wcslen(x) + 1) {
                GUID g;
                if (CLSIDFromString(x, &g) == NOERROR) guid.push_back(g);
            }
        }
        SetupDiDestroyDeviceInfoList(set);
        for (const GUID &g : guid)
            if (apriGuid(g)) return true;
        if (!guid.empty()) perche = "interfaccia HaloOS video non apribile (in uso?)";
        return false;
    }
    bool senzaDriver = false;
    DWORD errore = 0;                        // ultimo errore di lettura, per il registro
    /// Un trasferimento (attesa massima 1 s): byte letti, 0 = niente, -1 = goggles staccati.
    int leggi(std::vector<uint8_t> &b) {
        ULONG n = 0;
        if (WinUsb_ReadPipe(w_, ep_, b.data(), ULONG(b.size()), &n, nullptr)) return int(n);
        const DWORD e = GetLastError();
        errore = e;
        return e == ERROR_SEM_TIMEOUT ? int(n) : -1;
    }
    void chiudi() {
        if (w_) { WinUsb_Free(w_); w_ = nullptr; }
        if (h_ != INVALID_HANDLE_VALUE) { CloseHandle(h_); h_ = INVALID_HANDLE_VALUE; }
    }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
    WINUSB_INTERFACE_HANDLE w_ = nullptr;
    UCHAR ep_ = 0;

    bool apriGuid(const GUID &g) {
        HDEVINFO set = SetupDiGetClassDevsW(&g, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE) return false;
        SP_DEVICE_INTERFACE_DATA id = { sizeof id };
        bool ok = false;
        for (DWORD i = 0; !ok && SetupDiEnumDeviceInterfaces(set, nullptr, &g, i, &id); i++) {
            DWORD n = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &id, nullptr, 0, &n, nullptr);
            if (!n) continue;
            std::vector<uint8_t> m(n);
            auto *det = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(m.data());
            det->cbSize = sizeof *det;
            if (!SetupDiGetDeviceInterfaceDetailW(set, &id, det, n, nullptr, nullptr)) continue;
            ok = apriPercorso(det->DevicePath);
        }
        SetupDiDestroyDeviceInfoList(set);
        return ok;
    }
    bool apriPercorso(const wchar_t *p) {
        h_ = CreateFileW(p, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) return false;
        USB_INTERFACE_DESCRIPTOR desc = {};
        if (!WinUsb_Initialize(h_, &w_) || !WinUsb_QueryInterfaceSettings(w_, 0, &desc) ||
            desc.bInterfaceClass != 0xFF || desc.bInterfaceSubClass != 0x48 || desc.bInterfaceProtocol != 0x4F) { chiudi(); return false; }
        for (UCHAR i = 0; i < desc.bNumEndpoints; i++) {
            WINUSB_PIPE_INFORMATION pi = {};
            if (WinUsb_QueryPipe(w_, 0, i, &pi) && pi.PipeType == UsbdPipeTypeBulk && (pi.PipeId & 0x80)) { ep_ = pi.PipeId; break; }
        }
        if (!ep_) { chiudi(); return false; }
        ULONG ms = 1000;
        WinUsb_SetPipePolicy(w_, ep_, PIPE_TRANSFER_TIMEOUT, sizeof ms, &ms);
        numero = desc.bInterfaceNumber;
        return true;
    }
};

}  // namespace

/// "Disconnect goggles": aspetta che i goggles siano tornati di serie (lo stop è già partito uscendo da riceviIntegra)
/// e lo dice. Se IM-TAP gira ancora, perché avviata da un altro programma o rimasta accesa, la ferma: l'ha chiesto
/// l'utente. Comandi del Mac (scollegaIntegra).
void Ricevitore::scollegaIntegra(const std::string &a) {
    auto ancora = [&] {
        if (!imtap_) return false;
        std::lock_guard<std::mutex> l(lucchetto_);
        return imtapIndirizzo_ == a;
    };
    auto di = [&](const std::string &t) { std::lock_guard<std::mutex> l(lucchetto_); st_.stato = Stato::senzaRete; st_.imtapDove = "INTEGRA off"; st_.nota = t; };
    di("Stopping IM-TAP on the goggles...");
    std::string esito = "The goggles don't answer. If you already unplugged the cable, restart the goggles: they start clean.";
    if (const std::wstring exe = trovaAdb(); !exe.empty()) {
        adbInUso(exe);
        const AdbIntegra adb(exe);
        const double inizio = adesso();
        bool fermata = false;
        int buone = 0;
        while (ancora() && adesso() - inizio < 30) {
            if (const std::string e = gogglesSbagliati(); !e.empty()) { esito = e; break; }   // ai G3 non si manda niente
            Sleep(1000);
            const std::string r = adb.sh("ps -A -o ARGS | grep -q 'imtap_[f]astusb.sh stop' && echo ferma; pidof dump_ffs >/dev/null && echo viva; "
                                         "[ -L " + std::string(kCartella) + "/enable_dump ] && echo flag; cat /sys/class/udc/*/state; echo fine", 4);
            auto c = [&](const char *t) { return r.find(t) != std::string::npos; };
            if (!c("fine")) { buone = 0; continue; }     // la USB si sta ricollegando
            if ((c("viva") || c("flag")) && !c("ferma")) {
                if (!fermata && adesso() - inizio > 5) {
                    fermata = true;
                    // il flag si toglie da qui: se l'ha lasciato un'altra IM-LINK, lo stop di IM-TAP può non toccarlo
                    if (c("flag")) adb.sh(std::string("rm -f ") + kCartella + "/enable_dump");
                    if (c("viva")) adb.sh(kImtapStop, 8);
                }
                buone = 0;
                continue;
            }
            buone = !c("ferma") && c("configured") ? buone + 1 : 0;
            if (buone >= 3) { esito = "SAFE"; break; }
        }
    }
    if (!ancora()) return;
    registro("scollegata: " + esito);
    di(esito);
    while (ancora()) Sleep(300);
}

void Ricevitore::riceviIntegra(const std::string &a) {
    auto cambia = [&](auto f) { std::lock_guard<std::mutex> l(lucchetto_); f(st_); };
    auto ancora = [&] {
        if (!imtap_) return false;
        std::lock_guard<std::mutex> l(lucchetto_);
        return imtapIndirizzo_ == a;
    };
    // senza goggles si riprova ogni 2 s: l'avviso resta fermo finché non cambia qualcosa (cancellandolo a ogni giro la
    // schermata lampeggiava, visto da Ivan il 21 dic 2026)
    cambia([](Statistiche &x) { x.imtapDove = "INTEGRA"; if (x.stato != Stato::senzaRete || x.nota.rfind("INTEGRA:", 0) != 0) x.nota.clear(); });
    const std::wstring exe = trovaAdb();
    if (exe.empty()) {
        cambia([](Statistiche &x) { x.stato = Stato::senzaRete; x.nota = "MISSING adb"; });
        g_manca = 1;
        g_ctrl[cAdb] = 2;
        while (ancora() && trovaAdb().empty()) Sleep(500);    // appena c'è si parte, senza riavviare l'app
        g_manca = 0;
        return;
    }
    g_ctrl[cAdb] = 1;
    ricordaAdb(exe);
    adbInUso(exe);
    AdbIntegra adb(exe);
    if (const std::string e = adb.accendi(); !e.empty()) {
        cambia([&](Statistiche &x) { x.stato = Stato::senzaRete; x.nota = e; });
        Sleep(2000);
        return;
    }
    maiSaltare_ = true;
    std::thread([adb] { adb.pulisci(); }).detach();      // in sottofondo: non tocca il dump in scrittura
    struct Fine {
        Ricevitore *r; const AdbIntegra &adb;
        // prima il flag, poi IM-TAP: fermandolo i goggles ricollegano la USB e adb sparisce per qualche secondo
        ~Fine() { adb.spegni(); adb.imtapFerma(); azzeraAvviso(); g_ctrl[cGoggles] = 0; g_ctrl[cImtap] = 0; r->maiSaltare_ = false; r->nascondiFino = 0; }
    } fine{ this, adb };
    bool dettoDriver = false;                            // l'avviso sul driver si dà una volta sola
    if (usbVeloceIntegra(a, adb, dettoDriver)) return;

    auto usoAdb = [&] { cambia([](Statistiche &x) { x.stato = Stato::attesa; x.imtapDove = "INTEGRA adb"; x.nota.clear(); }); };
    usoAdb();
    double controllato = adesso(), provata = adesso();
    bool caduto = false;
    while (ancora()) {
        // la USB veloce può comparire dopo (IM-TAP avviato a mano, driver appena installato): si passa a lei appena c'è
        if (riceviIntegraUsb(a, adb, dettoDriver)) return;
        // adb è caduto (goggles riavviati o cavo staccato): appena rispondono si riprova da capo, una volta.
        // Subito dopo un tentativo fallito si riaccende solo il flag: fermando IM-TAP i goggles ricollegano la USB e adb
        // cade per quello (altrimenti si riproverebbe all'infinito).
        if (caduto && adb.risponde()) {
            if (const std::string e = adb.accendi(); !e.empty()) {   // ancora in avvio: si riprova
                registro(e);
                cambia([&](Statistiche &x) { x.stato = Stato::senzaRete; x.nota = e; });
                Sleep(2000);
                continue;
            }
            caduto = false;
            if (adesso() - provata > 15) {
                if (usbVeloceIntegra(a, adb, dettoDriver)) return;
                provata = adesso();
            }
            usoAdb();
        }
        const std::string f = adb.ultimo();
        if (f.size() < 4 || f.compare(f.size() - 4, 4, ".bin") != 0) {
            if (!adb.risponde()) {                       // riavviati anche senza lettura in corso: il flag in RAM è perso
                caduto = true;
                g_ctrl[cGoggles] = 2;
                g_ctrl[cImtap] = 0;
                const std::string no = gogglesSbagliati();   // G3 collegati a lettura avviata
                cambia([&](Statistiche &x) { x.stato = Stato::senzaRete; x.nota = !no.empty() ? no : "INTEGRA: the goggles don't answer on adb. If it lasts, unplug and replug the USB-C cable or restart the goggles."; });
                Sleep(1000);
                continue;
            }
            cambia([](Statistiche &x) { x.stato = Stato::attesa; x.nota = "INTEGRA: ready. Now turn on the O4 (always last). If it is already on, turn it off and on."; });
            Sleep(1000);
            continue;
        }
        adb.chiudiLettori();                             // uno solo alla volta
        registro("leggo " + f + " (e i dump nuovi a ogni link)");
        Processo p;
        if (!p.avvia(adb.adb, { "exec-out", kScript }, false)) { Sleep(1000); continue; }
        bool hevc = false;
        std::vector<uint8_t> par = adb.intestazione(f, hevc);
        registro(par.empty() ? "flusso H.264 (parametri di riserva)" : hevc ? "flusso H.265" : "flusso H.264");
        if (par.empty()) par = kParametri;
        { std::lock_guard<std::mutex> l(mcoda_); cercaSPS_ = true; }
        nascondiFino = adesso() + kRicostruzione;
        metti(par, adesso());
        std::atomic<double> ultimoDato{ adesso() };
        std::atomic<bool> finito{ false };
        std::atomic<uint64_t> letti{ 0 };
        std::thread lettore([&] {                        // ReadFile blocca: in un altro thread
            std::vector<uint8_t> b(256 << 10);
            DWORD n = 0;
            while (ReadFile(p.out, b.data(), DWORD(b.size()), &n, nullptr) && n > 0) {
                const double ora = adesso();
                metti(Dati(b.begin(), b.begin() + n), ora);
                letti += n;
                ultimoDato = ora;
                cambia([n](Statistiche &x) { x.stato = Stato::video; x.nota.clear(); x.byte += n; x.ricevuti++; });
            }
            finito = true;
        });
        double cercataUsb = adesso(), scritto = adesso();
        uint64_t prima = 0, immPrima = immagini;
        while (ancora() && !finito) {
            Sleep(50);
            const double ora = adesso();
            if (ora - cercataUsb > 3) {
                cercataUsb = ora;
                LettoreUsb u;
                std::string perche;
                if (u.apri(perche)) { registro("USB veloce comparsa: lascio adb"); break; }
            }
            const Statistiche s = statistiche();
            if (ora - scritto > 5) {
                const uint64_t t = letti;
                if (t != prima) registro("adb: " + std::to_string(int(double(t - prima) * 8 / 1e6 / (ora - scritto) + 0.5)) + " Mbit/s, " + std::to_string(int(double(immagini - immPrima) / (ora - scritto) + 0.5)) + " FPS " + s.codec + ", totale " + std::to_string(t >> 20) + " MB");
                prima = t;
                immPrima = immagini;
                scritto = ora;
            }
            if (ora - ultimoDato > 3 && s.stato == Stato::video) {
                cambia([](Statistiche &x) { x.stato = Stato::attesa; });
                std::thread([adb] { adb.fotografa("video fermo da 3 s (adb)"); }).detach();
            }
            // dump fermo: i goggles ne aprono uno nuovo solo a ogni link della O4
            if (ora - ultimoDato > 4 && s.stato != Stato::video && s.nota.empty())
                cambia([](Statistiche &x) { x.stato = Stato::attesa; x.nota = "INTEGRA: ready. Now turn on the O4 (always last). If it is already on, turn it off and on."; });
            if (ora - controllato > 15) { controllato = ora; const int t = turnoAvviso(); std::thread([adb, t] { controlla(adb, true, t); }).detach(); }
        }
        if (finito) {
            caduto = true;
            DWORD c = 0;
            if (WaitForSingleObject(p.proc, 500) == WAIT_OBJECT_0) GetExitCodeProcess(p.proc, &c);
            registro("adb ha chiuso la lettura (codice " + std::to_string(c) + "), totale " + std::to_string(letti >> 20) + " MB");
            std::thread([adb] { adb.fotografa("dopo la chiusura di adb"); }).detach();
        }
        if (p.proc) TerminateProcess(p.proc, 1);
        lettore.join();
        p.ferma();
        registro("lettura finita");
        Sleep(300);
    }
}

/// USB veloce, avviando IM-TAP se è installato e non gira (i goggles ricollegano la USB, ~5 s).
/// false = non disponibile (si usa adb).
bool Ricevitore::usbVeloceIntegra(const std::string &a, AdbIntegra &adb, bool &dettoDriver) {
    auto ancora = [&] {
        if (!imtap_) return false;
        std::lock_guard<std::mutex> l(lucchetto_);
        return imtapIndirizzo_ == a;
    };
    bool senzaDriver = false;
    if (riceviIntegraUsb(a, adb, dettoDriver, &senzaDriver)) return true;
    if (senzaDriver) return false;                       // l'interfaccia c'è già: avviare IM-TAP non serve
    if (!adb.imtapInstallato() || adb.imtapAttivo()) { registro("USB veloce assente: uso adb"); return false; }
    { std::lock_guard<std::mutex> l(lucchetto_); st_.stato = Stato::attesa; st_.nota = "INTEGRA: starting IM-TAP fast USB on the goggles... Keep the O4 off for now."; }
    adb.imtapAvvia();
    const double fine = adesso() + 25;
    while (adesso() < fine && ancora()) {
        Sleep(1000);
        if (riceviIntegraUsb(a, adb, dettoDriver, &senzaDriver)) return true;
        // Windows senza WinUSB: IM-TAP resta avviato, perché il driver si può installare solo mentre l'interfaccia c'è.
        // Appena c'è, il ciclo adb la trova e ci passa. Si ferma cambiando sorgente o chiudendo l'app.
        if (senzaDriver) return false;
    }
    if (ancora()) registro("USB veloce IM-TAP non comparsa: uso adb");
    adb.imtapFerma();
    return false;
}

/// Integra via USB veloce. false = interfaccia assente o senza driver (si usa adb). true = usata finché c'era o finché
/// la sorgente resta questa.
bool Ricevitore::riceviIntegraUsb(const std::string &a, AdbIntegra &adb, bool &dettoDriver, bool *senzaDriver) {
    auto cambia = [&](auto f) { std::lock_guard<std::mutex> l(lucchetto_); f(st_); };
    auto ancora = [&] {
        if (!imtap_) return false;
        std::lock_guard<std::mutex> l(lucchetto_);
        return imtapIndirizzo_ == a;
    };
    LettoreUsb u;
    std::string perche;
    if (!u.apri(perche)) {
        if (senzaDriver) *senzaDriver = u.senzaDriver;
        g_manca = u.senzaDriver ? 2 : 0;
        if (u.senzaDriver) g_ctrl[cDriver] = 2;
        if (u.senzaDriver && !dettoDriver) {
            dettoDriver = true;
            registro("USB veloce: " + perche + ", uso adb");
            avvisoIntegra(L"INTEGRA: fast USB needs the WinUSB driver: the steps are in the panel, Source. Using adb: max 25 Mbit/s, O4 on for 1 minute at most.", 15, turnoAvviso());
        }
        return false;
    }
    g_manca = 0;
    g_ctrl[cDriver] = 1;                                 // aperta: il driver c'è
    azzeraAvviso();                                      // l'avviso sul limite di adb (o sul driver) qui non vale
    registro("USB veloce: interfaccia " + std::to_string(u.numero) + " aperta");
    cambia([](Statistiche &x) { x.stato = Stato::attesa; x.imtapDove = "INTEGRA USB"; x.nota = "INTEGRA: fast USB ready. Now turn on the O4 (always last). If it is already on, turn it off and on."; x.codec.clear(); });
    { std::lock_guard<std::mutex> l(mcoda_); cercaSPS_ = true; }
    std::vector<uint8_t> b(1 << 20);
    bool primo = true, halo = false;
    DeframerHalo df;
    double ultimoDato = adesso(), inizio = 0, controllato = adesso(), scritto = adesso();
    uint64_t letti = 0, prima = 0, immPrima = immagini;
    while (ancora()) {
        const int n = u.leggi(b);
        const double ora = adesso();
        if (n < 0) {
            registro("USB veloce: errore di lettura " + std::to_string(u.errore) + ", totale " + std::to_string(letti >> 20) + " MB");
            cambia([](Statistiche &x) { x.stato = Stato::senzaRete; x.nota = "INTEGRA: fast USB disconnected."; });
            break;
        }
        letti += uint64_t(n);
        if (ora - scritto > 5) {
            if (letti != prima) registro("USB veloce: " + std::to_string(int(double(letti - prima) * 8 / 1e6 / (ora - scritto) + 0.5)) + " Mbit/s, " + std::to_string(int(double(immagini - immPrima) / (ora - scritto) + 0.5)) + " FPS " + statistiche().codec + ", totale " + std::to_string(letti >> 20) + " MB");
            prima = letti;
            immPrima = immagini;
            scritto = ora;
        }
        if (n == 0) {
            if (ora - ultimoDato > 3 && statistiche().stato == Stato::video) {    // O4 spenta: si aspetta il prossimo link
                cambia([](Statistiche &x) { x.stato = Stato::attesa; x.nota = "INTEGRA: fast USB ready. Now turn on the O4."; });
                std::thread([adb] { adb.fotografa("video fermo da 3 s (USB veloce)"); }).detach();
            }
            continue;
        }
        if (primo) {
            // con le intestazioni "H26S" di HaloOS o il dump così com'è (Annex-B): lo dicono i primi 4 byte.
            // L'immagine si ricostruisce a strisce in ~1,3 s: intanto non si mostra.
            primo = false;
            inizio = ora;
            nascondiFino = ora + kRicostruzione;
            halo = n >= 4 && u32(b.data()) == kMagic;
            registro(halo ? "USB veloce: pacchetti HaloOS" : "USB veloce: dump Annex-B");
        }
        ultimoDato = ora;
        std::vector<std::vector<uint8_t>> pezzi;
        if (halo) pezzi = df.aggiungi(b.data(), size_t(n));
        else pezzi.emplace_back(b.begin(), b.begin() + n);
        for (auto &d : pezzi) {
            const size_t k = d.size();
            metti(std::move(d), ora);
            cambia([k](Statistiche &x) { x.stato = Stato::video; x.nota.clear(); x.byte += k; x.ricevuti++; });
        }
        // il dump comincia a metà (niente VPS/SPS): finché la O4 non si ricollega non c'è immagine
        if (ora - inizio > 3 && statistiche().codec.empty())
            cambia([](Statistiche &x) { x.nota = "INTEGRA: the video started mid-stream. Turn the O4 off and on: the picture starts clean at the next link."; });
        if (ora - controllato > 15) { controllato = ora; const int t = turnoAvviso(); std::thread([adb, t] { controlla(adb, false, t); }).detach(); }
    }
    registro("USB veloce: interfaccia chiusa");
    return true;
}

// ---- Watchdog IM-TAP dei G3 ----
// IM-TAP su Windows lascia in %USERPROFILE%\\.imtap il suo programma Python e imtap_watchdog.bat (attività pianificata "IM-TAP
// Watchdog", a ogni accesso, in una finestra nera). Da qui si lancia lo stesso programma, così com'è: senza finestra, con adb
// nel PATH (lui lo cerca solo lì: senza, "WinError 2") e solo finché la sorgente è G3 · IM-TAP, perché con l'Integra darebbe
// fastidio. IM-LINK non installa né modifica IM-TAP.
namespace {
HANDLE g_tapProc = nullptr, g_tapJob = nullptr;
std::atomic<int> g_tapStato{ 0 };
bool g_tapVoluto = false;

/// true se il processo scritto nel file di blocco di IM-TAP è un Python ancora vivo.
bool tapVivo(const std::wstring &blocco) {
    FILE *g = _wfopen(blocco.c_str(), L"rbN");           // N: i programmi lanciati non lo ereditano
    if (!g) return false;
    unsigned long pid = 0;
    const bool letto = fscanf(g, "%lu", &pid) == 1;
    fclose(g);
    HANDLE h = letto && pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    if (!h) return false;
    wchar_t n[MAX_PATH] = {};
    DWORD k = MAX_PATH, c = 0;
    const bool vivo = GetExitCodeProcess(h, &c) && c == STILL_ACTIVE && QueryFullProcessImageNameW(h, 0, n, &k) && StrStrIW(n, L"\\py");
    CloseHandle(h);
    return vivo;
}

void tapFerma() {
    if (g_tapJob) { CloseHandle(g_tapJob); g_tapJob = nullptr; }      // KILL_ON_JOB_CLOSE: vale anche se l'app cade
    if (g_tapProc) { WaitForSingleObject(g_tapProc, 2000); CloseHandle(g_tapProc); g_tapProc = nullptr; registro("IM-TAP G3: watchdog fermato"); }
}

int tapAvvia() {
    wchar_t u[MAX_PATH] = {};
    if (const DWORD n = GetEnvironmentVariableW(L"USERPROFILE", u, MAX_PATH); n == 0 || n >= MAX_PATH) return 2;
    const std::wstring dir = std::wstring(u) + L"\\.imtap";
    // riga del .bat di IM-TAP: "python" "programma"
    FILE *f = _wfopen((dir + L"\\imtap_watchdog.bat").c_str(), L"rb");
    if (!f) return 2;
    char b[2048] = {};
    fread(b, 1, sizeof b - 1, f);
    fclose(f);
    std::vector<std::wstring> t;
    for (const char *p = strchr(b, '"'); p && t.size() < 2; ) {
        const char *q = strchr(p + 1, '"');
        if (!q) break;
        wchar_t w[MAX_PATH] = {};
        MultiByteToWideChar(CP_ACP, 0, p + 1, int(q - p - 1), w, MAX_PATH - 1);
        t.push_back(w);
        p = strchr(q + 1, '"');
    }
    if (t.size() < 2 || GetFileAttributesW(t[1].c_str()) == INVALID_FILE_ATTRIBUTES) return 2;
    const std::wstring adb = trovaAdb();
    if (adb.empty()) return 5;
    adbInUso(adb);
    // file di blocco di IM-TAP: se il processo c'è ancora è già aperto; se è rimasto da prima si toglie, perché su Windows
    // il programma con un blocco vecchio si chiude con un errore
    const std::wstring tmp = dir.substr(0, 2) + L"\\tmp", blocco = tmp + L"\\imtap_watchdog.pid";
    CreateDirectoryW(tmp.c_str(), nullptr);
    wchar_t temp[MAX_PATH] = {};                         // le versioni nuove di IM-TAP lo tengono in %TEMP% e lo gestiscono bene
    GetTempPathW(MAX_PATH, temp);
    if (tapVivo(blocco) || tapVivo(std::wstring(temp) + L"imtap_watchdog.pid")) return 3;
    // la cancellazione può completarsi un attimo dopo: si aspetta che spariscano, se no si riprova al giro dopo
    for (const std::wstring &f : { blocco, std::wstring(temp) + L"imtap_watchdog.pid" }) {
        for (int i = 0; i < 10 && GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES; i++) { DeleteFileW(f.c_str()); Sleep(30); }
        if (GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES) return 0;
    }
    std::wstring env;
    const std::wstring dove = adb.substr(0, adb.rfind(L'\\'));
    bool messo = false;
    if (wchar_t *e = GetEnvironmentStringsW()) {
        for (const wchar_t *p = e; *p; p += wcslen(p) + 1) {
            std::wstring r(p);
            if (_wcsnicmp(p, L"PATH=", 5) == 0) { r = L"PATH=" + dove + L";" + r.substr(5); messo = true; }
            if (_wcsnicmp(p, L"PYTHONIOENCODING=", 17) != 0) env.append(r).push_back(L'\0');
        }
        FreeEnvironmentStringsW(e);
    }
    if (!messo) env.append(L"PATH=" + dove).push_back(L'\0');
    env.append(L"PYTHONIOENCODING=utf-8").push_back(L'\0');
    env.push_back(L'\0');
    SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE };
    HANDLE log = CreateFileW((Impostazioni::cartella() + L"\\imtap.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = log;
    PROCESS_INFORMATION pi = {};
    std::wstring riga = L"\"" + t[0] + L"\" -u \"" + t[1] + L"\"";
    const BOOL ok = CreateProcessW(nullptr, riga.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, env.data(), dir.c_str(), &si, &pi);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) { registro("IM-TAP G3: Python non parte, errore " + std::to_string(GetLastError())); return 4; }
    // solo il watchdog sta nel job: un comando adb già partito finisce per conto suo, non a metà
    g_tapJob = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
    if (!SetInformationJobObject(g_tapJob, JobObjectExtendedLimitInformation, &li, sizeof li) || !AssignProcessToJobObject(g_tapJob, pi.hProcess)) {
        TerminateProcess(pi.hProcess, 1);                // senza job resterebbe acceso anche con l'Integra
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(g_tapJob);
        g_tapJob = nullptr;
        return 4;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    g_tapProc = pi.hProcess;
    registro("IM-TAP G3: watchdog avviato");
    return 1;
}
}  // namespace

int tapG3Stato() { return g_tapStato; }
int gogglesCavo();                                       // sotto, con Auto: 1 G3/N3, 2 Integra (per nome, non solo per ID)

void tapG3(bool voluto) {
    static double provato = 0;
    if (voluto != g_tapVoluto) {
        g_tapVoluto = voluto;
        if (!voluto) { tapFerma(); g_tapStato = 0; return; }
        provato = 0;
    }
    if (!voluto) return;
    static double visto = 0;
    static int usb = 0;
    if (adesso() - visto > 1) { visto = adesso(); usb = gogglesCavo(); }
    if (usb & 2) {                                       // mai con l'Integra sul cavo
        if (g_tapProc) tapFerma();
        g_tapStato = 7;
        return;
    }
    if (g_tapProc) {
        if (WaitForSingleObject(g_tapProc, 0) != WAIT_OBJECT_0) return;
        tapFerma();
        g_tapStato = 4;                                  // non si rilancia da solo: si guarda il registro
        return;
    }
    if (usb == 0) { if (g_tapStato != 4) g_tapStato = 6; return; }   // si parte quando i G3 sono sul cavo
    // manca adb o c'è già l'altra finestra: appena si sistema si parte
    if (g_tapStato == 4 || (g_tapStato != 0 && adesso() - provato < 2)) return;
    provato = adesso();
    g_tapStato = tapAvvia();
}

// ---- Sorgente "Auto (USB)" ----
// Porta di mac/app/SorgenteAuto.swift (24 dic 2026, regole di Ivan): guarda che goggles ci sono sul cavo e sceglie da sola.
//   Integra → INTEGRA · IM-TAP;  N3 → IM-TAP (non hanno la liveview DJI);
//   G3 con IM-TAP in ascolto → IM-TAP;  G3 di serie (niente adb) → liveview DJI sul cavo (OTG).
// Mai il Wi-Fi: quello si sceglie a mano. Senza goggles sul cavo si resta sull'ultima scelta e si aspetta.
// Sola lettura: sui goggles legge /proc/net/tcp e basta.
namespace {
struct CavoAuto {
    bool integra = false, g3 = false, n3 = false;
    bool operator==(const CavoAuto &o) const { return integra == o.integra && g3 == o.g3 && n3 == o.n3; }
    bool operator!=(const CavoAuto &o) const { return !(*this == o); }
    bool vuoto() const { return !integra && !g3; }
};

/// Un G3 con HaloOS può presentarsi come 2ca3:0021, l'ID dell'Integra: lo dice il nome (come classifica() del Mac).
void classificaAuto(int prodotto, std::wstring nome, CavoAuto &c) {
    CharUpperBuffW(nome.data(), DWORD(nome.size()));
    if (nome.find(L"GOGGLES_N3") != std::wstring::npos) { c.g3 = true; c.n3 = true; }
    else if (prodotto == 0x20 || (prodotto == 0x21 && nome.find(L"GOGGLES3") != std::wstring::npos)) c.g3 = true;
    else if (prodotto == 0x21) c.integra = true;
}

CavoAuto cavoAuto() {
    static const DEVPROPKEY kBus = { { 0x540b947e, 0x8b40, 0x45bc, { 0xa8, 0xa2, 0x6a, 0x0b, 0x89, 0x4c, 0xbd, 0xa2 } }, 4 };
    CavoAuto c;
    const HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return c;
    SP_DEVINFO_DATA d = { sizeof d };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); i++) {
        wchar_t id[512] = {};
        if (!SetupDiGetDeviceInstanceIdW(set, &d, id, 511, nullptr)) continue;
        _wcsupr_s(id);
        const wchar_t *v = wcsstr(id, L"VID_2CA3&PID_");
        if (!v || wcsstr(id, L"&MI_")) continue;               // solo il dispositivo, non le sue interfacce
        const int prodotto = int(wcstol(v + 13, nullptr, 16));
        std::wstring nome;
        wchar_t t[512] = {};
        DEVPROPTYPE tipo = 0;
        if (SetupDiGetDevicePropertyW(set, &d, &kBus, &tipo, reinterpret_cast<BYTE *>(t), sizeof t - 2, nullptr, 0) && tipo == DEVPROP_TYPE_STRING) nome = t;
        for (DWORD p : { DWORD(SPDRP_FRIENDLYNAME), DWORD(SPDRP_DEVICEDESC) }) {
            wchar_t u[512] = {};
            if (SetupDiGetDeviceRegistryPropertyW(set, &d, p, nullptr, reinterpret_cast<BYTE *>(u), sizeof u - 2, nullptr)) nome += std::wstring(L" ") + u;
        }
        classificaAuto(prodotto, nome, c);
    }
    SetupDiDestroyDeviceInfoList(set);
    return c;
}
}  // namespace

/// Per il watchdog IM-TAP: un G3 HaloOS o un N3 possono avere l'ID dell'Integra (2ca3:0021); li distingue il nome.
int gogglesCavo() {
    const CavoAuto c = cavoAuto();
    return (c.g3 ? 1 : 0) | (c.integra ? 2 : 0);
}
namespace {

/// IM-TAP in ascolto sulla 5901 (0x170D, stato 0A)? adb da solo non basta: c'è anche con altre mod o con IM-TAP spento.
bool inAscolto(const std::string &proc) {
    for (size_t p = 0; (p = proc.find(':', p)) != std::string::npos; p++) {
        if (_strnicmp(proc.c_str() + p, ":170D ", 6) != 0) continue;
        // ":170D 00000000:0000 0A": porta locale, poi indirizzo remoto con porta 0000, poi lo stato
        size_t q = proc.find_first_not_of(' ', p + 5);
        if (q == std::string::npos) break;
        const size_t due = proc.find(':', q);
        if (due == std::string::npos || proc.compare(due, 6, ":0000 ") != 0) continue;
        const size_t st = proc.find_first_not_of(' ', due + 5);
        if (st != std::string::npos && _strnicmp(proc.c_str() + st, "0A", 2) == 0 && (st + 2 >= proc.size() || isspace(static_cast<unsigned char>(proc[st + 2])))) return true;
    }
    return false;
}

bool tapInAscolto() {
    if (adbFinito()) return false;
    const std::wstring adb = trovaAdb();
    if (adb.empty()) return false;
    adbInUso(adb);
    return inAscolto(esegui(adb, { "shell", "cat /proc/net/tcp /proc/net/tcp6 2>/dev/null | grep -i ':170D '" }, 4, false));
}

/// La regola, senza effetti. `prima` resta quando sul cavo non c'è niente: l'Integra sparisce per qualche secondo mentre
/// avvia la USB veloce, e cambiare sorgente lì fermerebbe l'avvio.
int decidiAuto(const CavoAuto &c, bool tap, int prima) {
    if (c.integra && c.g3) return prima >= 0 ? prima : kAutoIntegra;   // due goggles: la schermata INTEGRA dice di staccarne uno
    if (c.integra) return kAutoIntegra;
    if (c.n3) return kAutoImtap;
    if (c.g3) return tap ? kAutoImtap : kAutoLiveview;
    return prima;
}

std::mutex g_mAuto;
bool g_autoAttivo = false, g_autoPartito = false, g_autoTapVideo = false;
int g_autoScelta = -1;

void giroAuto() {
    bool tap = false;
    int mancate = 0;
    double ultimo = -10;
    CavoAuto prima;
    for (;;) {
        bool attivo, tapVideo;
        { std::lock_guard<std::mutex> l(g_mAuto); attivo = g_autoAttivo; tapVideo = g_autoTapVideo; }
        if (!attivo) { tap = false; mancate = 0; ultimo = -10; prima = CavoAuto(); Sleep(300); continue; }
        const CavoAuto c = cavoAuto();
        const double ora = adesso();
        if (c != prima) { prima = c; ultimo = -10; if (c.g3) { tap = false; mancate = 0; } }
        if (c.g3 && !c.n3 && !c.integra && !tapVideo && ora - ultimo > 3) {
            ultimo = ora;
            // per lasciare IM-TAP servono 3 giri a vuoto: un suo riavvio non deve far saltare la sorgente
            if (tapInAscolto()) { tap = true; mancate = 0; } else if (++mancate >= 3) tap = false;
        }
        {
            std::lock_guard<std::mutex> l(g_mAuto);
            if (g_autoAttivo) {
                const int n = decidiAuto(c, tap, g_autoScelta);
                if (n != g_autoScelta) registro("AUTO: " + std::string(n == kAutoIntegra ? "integra" : n == kAutoImtap ? "imtap" : n == kAutoLiveview ? "liveview" : "-"));
                g_autoScelta = n;
            }
        }
        Sleep(1000);
    }
}
}  // namespace

void autoAttiva(bool si) {
    bool avvia = false;
    {
        std::lock_guard<std::mutex> l(g_mAuto);
        if (si && !g_autoAttivo) g_autoScelta = -1;
        g_autoAttivo = si;
        if (si && !g_autoPartito) { g_autoPartito = true; avvia = true; }
    }
    if (avvia) std::thread(giroAuto).detach();
}
int autoScelta() { std::lock_guard<std::mutex> l(g_mAuto); return g_autoAttivo ? g_autoScelta : -1; }
void autoTapVideo(bool si) { std::lock_guard<std::mutex> l(g_mAuto); g_autoTapVideo = si; }
