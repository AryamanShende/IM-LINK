#!/usr/bin/env bash
# Costruisce la cartella "win/STX Link" (Windows 10/11 a 64 bit) su Linux o Mac, e il suo .zip.
# Compilatore: llvm-mingw dentro win/strumenti/, oppure mingw-w64 di Homebrew.
set -euo pipefail
cd "$(dirname "$0")"
# Funzioni non ancora pubbliche (come mac/app/costruisci.sh): NOME (flag #if NOME) e il suo file.
# Senza opzioni: build di Ivan con tutto, in "win/STX Link". Con --pubblica: senza queste funzioni,
# in "win/pubblica/STX Link".
PRIVATE=()
PUBBLICA=0
for a in "$@"; do case "$a" in --pubblica) PUBBLICA=1 ;; esac; done
FLAG=(${FLAG[@]+"${FLAG[@]}"}); EXTRA=(${EXTRA[@]+"${EXTRA[@]}"})
if [ $PUBBLICA = 0 ]; then
  for p in ${PRIVATE[@]+"${PRIVATE[@]}"}; do FLAG+=(-D "${p%%:*}=1"); [ -n "${p#*:}" ] && EXTRA+=("${p#*:}"); done
fi
for d in ../strumenti/llvm-mingw*/bin; do
  if [ -d "$d" ]; then PATH="$(cd "$d" && pwd):$PATH"; fi
done
P=x86_64-w64-mingw32
command -v $P-g++ >/dev/null && command -v $P-windres >/dev/null ||
  { echo "Manca il compilatore per Windows (vedi win/LEGGIMI.md)."; exit 1; }

FF=../terzi/ffmpeg-h264
[ -f "$FF/lib/libavformat.a" ] || ./ffmpeg.sh

if [ $PUBBLICA = 1 ]; then BASE=../pubblica; mkdir -p "$BASE"; else BASE=..; fi
OUT="$BASE/STX Link"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# numero di build = data e ora, come il Mac; nelle proprietà dell'exe i numeri 3 e 4 sono mese-giorno e ore-minuti
BUILD=$(date +%Y%m%d.%H%M)
printf '#define IML_BUILD "%s"\n#define IML_BUILD_W L"%s"\n#define IML_BUILD_N %d,%d\n' \
  "$BUILD" "$BUILD" "$((10#${BUILD:4:4}))" "$((10#${BUILD:9:4}))" >"$T/build.h"
# logo (tondo) dentro l'exe: app/logo.jpg, fatto da icona.py
cp logo.jpg "$T/logo.jpg"
$P-windres -c 65001 -I"$T" imlink.rc -O coff -o "$T/imlink.o"
# stabilizzatore e LUT: stesso codice C di IM-LINK Mac
$P-gcc -std=c11 -O3 -Wall -c stab.c -o "$T/stab.o"
$P-gcc -std=c11 -O2 -Wall -c lut.c -o "$T/lut.o"
# Spout2 2.007.018 (BSD, per OBS): sorgenti ufficiali in terzi/scaricati, compilati così come sono
SP=../terzi/scaricati/spout2-2.007.018
mkdir -p "$T/spout"
cp "$SP"/SpoutGL/*.cpp "$SP"/SpoutGL/*.h "$SP"/SpoutDirectX/SpoutDX/*.cpp "$SP"/SpoutDirectX/SpoutDX/*.h "$T/spout/"
SPO=()
for f in "$T"/spout/*.cpp; do
  o="${f%.cpp}.o"
  $P-g++ -std=c++17 -O2 -w -mssse3 -D_WIN32_WINNT=0x0A00 -DNOMINMAX -c "$f" -o "$o"   # SSSE3: tutti i PC a 64 bit con Windows 10/11
  SPO+=("$o")
done
# -static: il codice del compilatore sta dentro l'exe. 0x0A00 = Windows 10.
$P-g++ -std=c++17 -O2 -mssse3 -Wall -Wextra -Wno-missing-field-initializers -Wno-unknown-pragmas -DUNICODE -D_UNICODE \
  -D_WIN32_WINNT=0x0A00 -DNOMINMAX -DWIN32_LEAN_AND_MEAN -I"$FF/include" -municode -mwindows -static \
  ${FLAG[@]+"${FLAG[@]}"} -I"$T" -I"$T/spout" main.cpp ricevitore.cpp decoder.cpp schermo.cpp registratore.cpp uscita.cpp pannello.cpp impostazioni.cpp \
  spout.cpp codifica.cpp audio.cpp diretta.cpp chiavi.cpp attesa.cpp osd.cpp regia.cpp regfinestra.cpp rivedi.cpp telefoni.cpp qr.cpp ${EXTRA[@]+"${EXTRA[@]}"} "${SPO[@]}" "$T/stab.o" "$T/lut.o" "$T/imlink.o" -o "$T/app.exe" \
  "$FF/lib/libavformat.a" "$FF/lib/libavcodec.a" "$FF/lib/libswresample.a" "$FF/lib/libavutil.a" \
  -L../terzi/deps/lib -lopenh264 -lvpl -l:libc++.a -l:libunwind.a -lsecur32 -lncrypt -lcrypt32 -lbcrypt -lstrmiids \
  -ld3d11 -ldxgi -ldxguid -ld3dcompiler -lws2_32 -liphlpapi -lwinmm -lshell32 -luser32 -lgdi32 -ladvapi32 -lole32 -loleaut32 -luuid -lwindowscodecs -lcomdlg32 -lshlwapi -lpsapi -lversion -lcomctl32 -lgdiplus -lmfplat -lmf -lmfreadwrite -lmfuuid -lwinusb -lsetupapi -lurlmon -lwinhttp -s
# Controllo: deve essere davvero un programma Windows a 64 bit (PE32+, x86-64, finestra).
python3 - "$T/app.exe" <<'C'
import struct, sys
b = open(sys.argv[1], "rb").read()
pe = struct.unpack_from("<I", b, 0x3c)[0]
assert b[:2] == b"MZ" and b[pe:pe + 4] == b"PE\0\0", "non è un exe"
assert struct.unpack_from("<H", b, pe + 4)[0] == 0x8664, "non è x86-64"
assert struct.unpack_from("<H", b, pe + 24)[0] == 0x20b, "non è a 64 bit"
assert struct.unpack_from("<H", b, pe + 24 + 68)[0] == 2, "non è un programma a finestra"
C
rm -rf "$OUT"                         # niente file vecchi rimasti dalle versioni prima
mkdir -p "$OUT"
cp "$T/app.exe" "$OUT/STX Link.exe"
# testi con a-capo di Windows (CRLF), per il Blocco note
crlf() { python3 -c 'import sys; d=open(sys.argv[1],"rb").read().replace(b"\r\n",b"\n").replace(b"\n",b"\r\n"); open(sys.argv[2],"wb").write(d)' "$1" "$2"; }
crlf "$FF/FFmpeg-LGPL.txt" "$OUT/FFmpeg-LGPL.txt"
crlf ../NOTICE "$OUT/NOTICE.txt"
crlf ../THIRD-PARTY-LICENSES.txt "$OUT/THIRD-PARTY-LICENSES.txt"
crlf ../README.txt "$OUT/README.txt"
crlf ../../LICENSE "$OUT/LICENSE.txt"
V=$(sed -n 's/^#define IML_VERSIONE *"\(.*\)"/\1/p' versione.h)
Z="STX-Link-$V.zip"
rm -f "$BASE/$Z"
( cd "$BASE" && zip -qrX "$Z" "STX Link" -x "*.DS_Store" )
echo "Fatto: $(cd "$BASE" && pwd)/$Z  (versione $V, build $BUILD)"
echo "SHA-256: $(shasum -a 256 "$BASE/$Z" | cut -d' ' -f1)"
