#!/usr/bin/env bash
# Downloads the single-header decoders and a Unicode font into the project.
set -e
cd "$(dirname "$0")"
mkdir -p src/third_party assets

get() { # url dest
  echo "-> $2"
  curl -fL --retry 3 -o "$2" "$1"
}

get https://raw.githubusercontent.com/lieff/minimp3/master/minimp3.h     src/third_party/minimp3.h
get https://raw.githubusercontent.com/lieff/minimp3/master/minimp3_ex.h  src/third_party/minimp3_ex.h
get https://raw.githubusercontent.com/mackron/dr_libs/master/dr_flac.h   src/third_party/dr_flac.h
get https://raw.githubusercontent.com/nothings/stb/master/stb_vorbis.c   src/third_party/stb_vorbis.c

# Font (optional, needed for Cyrillic / non-latin titles). Tries a few mirrors, never fails the build.
if [ ! -f assets/font.ttf ]; then
  for u in \
    "https://github.com/notofonts/notofonts.github.io/raw/main/fonts/NotoSans/hinted/ttf/NotoSans-Regular.ttf" \
    "https://github.com/googlefonts/roboto/raw/main/src/hinted/Roboto-Regular.ttf" \
    "https://github.com/dejavu-fonts/dejavu-fonts/raw/master/ttf/DejaVuSans.ttf"; do
    if curl -fL --retry 2 -o assets/font.ttf "$u" 2>/dev/null && [ -s assets/font.ttf ]; then
      echo "-> font ok: $u"; break
    fi
    rm -f assets/font.ttf
  done
  [ -f assets/font.ttf ] || echo "!! no font downloaded - put any .ttf at assets/font.ttf yourself (optional)"
fi
echo "done."
