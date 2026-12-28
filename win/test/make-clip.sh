#!/usr/bin/env bash
# Makes the H.264 clip that fake_goggles.py sends to the app: 1440x1080, 30 fps, about 10 Mbit/s, like the
# goggles' liveview. The 12 squares at the top hold the frame number in binary, so a viewer can measure delay.
set -euo pipefail
OUT=${1:-clip.h264}
F="noise=alls=8:allf=t,drawbox=x=0:y=0:w=iw:h=100:color=black:t=fill"
for i in $(seq 0 11); do
  F="$F,drawbox=x=$((60 + i * 110)):y=10:w=80:h=80:color=white:t=fill:enable='gte(mod(n,$((2 ** (i + 1)))),$((2 ** i)))'"
done
ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=1440x1080:rate=30:duration=20" -vf "$F,format=yuv420p" \
  -c:v libx264 -preset veryfast -tune zerolatency -profile:v main -b:v 10M -maxrate 10M -bufsize 2M -g 30 \
  -x264-params "aud=1:repeat-headers=1:slices=1:sliced-threads=0:colorprim=bt709:transfer=bt709:colormatrix=bt709" -f h264 "$OUT"
ls -l "$OUT"
