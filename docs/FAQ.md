# IM-LINK — FAQ & Troubleshooting

Common problems and fixes. English first, **Italiano più sotto**.
Still stuck? Open an [Issue](../../issues) or write to [@\_ivanmole\_](https://www.instagram.com/_ivanmole_/).

---

## English

### The app won't open

- **Mac — "damaged" or "unidentified developer".** IM-LINK is free and not notarized by Apple.
  Open **Terminal**, paste this once and press Return:
  ```bash
  xattr -dr com.apple.quarantine "/Applications/IM-LINK Mac.app"
  ```
  Needed again after each new version. If it still won't open: right-click the app › **Open**,
  or **System Settings › Privacy & Security › Open anyway**.
- **Windows — "Windows protected your PC".** Click **More info › Run anyway**.
  There is no installer: right-click the zip › **Properties › Unblock**, then **Extract All**, and keep the files together.
- **Work/managed computer (MDM).** Locked-down Macs and PCs can block unsigned apps completely — you may not be able to allow them. Try on a personal computer.

### No video / goggles not detected

- Turn the **goggles and the drone on**, and **close DJI Fly** on your phone (it can grab the stream).
- Use a **USB-C *data* cable** — many cables are charge-only and won't carry data.
- On **Goggles 3**, turn on **Settings › About › OTG Wired Connection to Computer**.
- Pick the right **source** in IM-LINK: **Auto (USB)** over the cable, or **DJI liveview** for Wi-Fi.
- **Mac:** if asked for **local network** access, click **Allow**.
- A **DJI firmware update** can change how the goggles share video; if it broke after an update, let us know.

### Share the video to phones (QR) doesn't work

- The phone must be on the **same Wi-Fi** as the computer.
- **Windows:** the first time, allow IM-LINK through the **firewall** (choose *Allow*).
- No Wi-Fi? Connect the computer to your **phone's hotspot** and scan from another phone on it.

### Requirements

- **Mac:** macOS 14+ on **Apple Silicon** (M1 or later). IM-LINK does not run on Intel Macs.
- **Windows:** 10 or 11, 64-bit.

---

## Italiano

### L'app non si apre

- **Mac — "danneggiata" o "sviluppatore non identificato".** IM-LINK è gratis e non certificata Apple.
  Apri il **Terminale**, incolla questa riga una volta e premi Invio:
  ```bash
  xattr -dr com.apple.quarantine "/Applications/IM-LINK Mac.app"
  ```
  Serve di nuovo dopo ogni nuova versione. Se non basta: tasto destro sull'app › **Apri**,
  oppure **Impostazioni di Sistema › Privacy e sicurezza › Apri comunque**.
- **Windows — "Windows protected your PC".** Clic su **Ulteriori informazioni › Esegui comunque**.
  Non c'è un installer: tasto destro sullo zip › **Proprietà › Sblocca**, poi **Estrai tutto**, e tieni i file insieme.
- **Computer aziendale (MDM).** Mac e PC bloccati possono vietare del tutto le app non firmate: a volte non si sbloccano nemmeno. Prova su un computer personale.

### Niente video / goggles non rilevati

- Accendi **goggles e drone** e **chiudi DJI Fly** sul telefono (si prende il flusso).
- Usa un **cavo USB-C DATI**: molti cavi sono solo-carica e non passano dati.
- Sui **Goggles 3** attiva **Impostazioni › Info › OTG Wired Connection to Computer**.
- Scegli la **sorgente** giusta in IM-LINK: **Auto (USB)** via cavo, **DJI liveview** per il Wi-Fi.
- **Mac:** se chiede l'accesso alla **rete locale**, clic su **Consenti**.
- Un **aggiornamento firmware DJI** può cambiare il modo in cui i goggles condividono il video: se si è rotto dopo un update, segnalacelo.

### Il QR ai telefoni non funziona

- Il telefono deve essere sulla **stessa Wi-Fi** del computer.
- **Windows:** la prima volta consenti IM-LINK nel **firewall** (scegli *Consenti*).
- Niente Wi-Fi? Collega il computer all'**hotspot del telefono** e inquadra da un altro telefono sulla stessa rete.

### Requisiti

- **Mac:** macOS 14+ su **Apple Silicon** (M1 o successivi). Non gira su Mac Intel.
- **Windows:** 10 o 11, 64-bit.

---

DJI and DJI Goggles are trademarks of SZ DJI Technology Co., Ltd.
IM-LINK is an independent project, not made, endorsed or affiliated with DJI.
