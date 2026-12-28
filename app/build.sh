#!/usr/bin/env bash
# Builds the PS5 Themes app on ps5-homebrew-ui in an x64 Linux container, the way Streambert Native is built. The
# kit is checked out at a pinned commit into a Docker volume; its downloads (.deps) and the compiler cache stay in
# volumes between runs.
#   app/build.sh          the app (title PPSA97103) -> app/out/PPSA97103, the folder for /data/homebrew/
#   app/build.sh check    the host checks only (tests/core_check.cpp), in the same image
#   app/build.sh shots <answers> <out>   the screens drawn on the PC (host/shots.cpp)
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
kit_commit=a8a6346ff37b9da06a9945e7c2237dd2a6ed6c40   # the commit Streambert Native runs on, on 13.42
title=PPSA97103

docker build --platform linux/amd64 -t ps5themes-native-build - < "$here/Dockerfile"

if [[ ${1:-} == check ]]; then
  # The QR codes the checks write are read back by zbarimg, a decoder that shares no code with ours.
  exec docker run --rm --platform linux/amd64 -v "$here:/n:ro" ps5themes-native-build bash -euo pipefail -c \
    'cd /n
     # Text saved as UTF-8 twice ("…" drawn as "â?¦" on the console, 1.4).
     ! LC_ALL=C grep -rnP "[\xc2\xc3][\x80-\xbf]\xc2[\x80-\xbf]" src || { echo "text encoded twice, above"; exit 1; }
     g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined -Isrc src/themes/*.cpp tests/core_check.cpp -o /tmp/c -lpthread
     mkdir -p /tmp/qr
     /tmp/c /tmp/qr
     for p in /tmp/qr/*.pgm; do
       read_back=$(zbarimg -q --raw "$p" 2>/dev/null | head -c -1)  # (its D-Bus complaints aside)
       [[ $read_back == "$(cat "${p%.pgm}.txt")" ]] || { echo "QR code ${p##*/} reads back as: $read_back"; exit 1; }
     done
     echo "QR codes read back: $(ls /tmp/qr/*.pgm | wc -l)"'
fi

if [[ ${1:-} == shots ]]; then
  # The screens on the PC: src/screen and src/themes with the kit's platform-neutral sources on Mesa's software
  # OpenGL, fed with the plugin's answers saved in <answers> (see host/shots.cpp). Needs a kit checkout: one build.
  answers="$(cd "${2:?usage: build.sh shots <answers dir> <out dir>}" && pwd)"
  mkdir -p "${3:?usage: build.sh shots <answers dir> <out dir>}"
  shots="$(cd "$3" && pwd)"
  # SHOTS_NETWORK=container:<a test plugin's container> lets the screens ask that plugin (SHOTS_LIVE: only the live preview).
  # SHOTS_SST=<folder with the console's SST-Roman.otf and SST-Medium.otf> draws the app's text in them, as on the console.
  exec docker run --rm --platform linux/amd64 ${SHOTS_NETWORK:+--network "$SHOTS_NETWORK"} ${SHOTS_LIVE:+-e SHOTS_LIVE=1} \
    ${SHOTS_AT:+-e SHOTS_AT="$SHOTS_AT"} \
    ${SHOTS_SST:+-v "$(cd "$SHOTS_SST" && pwd):/sst:ro" -e SHOTS_SST=/sst} \
    -v ps5themes-native-kit:/kit:ro -v ps5themes-native-ccache:/root/.cache/ccache \
    -v "$here/src:/app:ro" -v "$here/../src:/plugin:ro" -v "$here/host:/host:ro" -v "$answers:/answers:ro" -v "$shots:/shots" \
    -v "$here/out/$title:/built:ro" \
    ps5themes-native-build bash /host/shots.sh
fi

# The kit's downloads are large; a first build takes them from Streambert's volume when there is one.
if ! docker volume inspect ps5themes-native-kit >/dev/null 2>&1 && docker volume inspect streambert-native-kit >/dev/null 2>&1; then
  docker volume create ps5themes-native-kit >/dev/null
  docker run --rm --platform linux/amd64 -v streambert-native-kit:/from:ro -v ps5themes-native-kit:/to \
    ps5themes-native-build cp -a /from/. /to/
fi

# The plugin the app starts when it isn't running (themes/starter.cpp): this repository's build (./build.sh at its
# top), or PLUGIN_ELF. Its SHA-256 and version are built into the app, which checks the copy before starting it.
plugin_elf="${PLUGIN_ELF:-$here/../build/ps5-theme.elf}"
[[ -f $plugin_elf ]] || { echo "no plugin build at $plugin_elf (set PLUGIN_ELF)"; exit 1; }
# Two sounds are Pixabay's, whose licence lets the app carry them but not this repository (README.md, Sounds and music).
for need in assets/sfx/glass/focus_01.wav assets/music/atmosphere-soundscape.ogg; do
  [[ -s $here/$need ]] || { echo "missing $need: see README.md, Sounds and music"; exit 1; }
done
plugin_elf="$(cd "$(dirname "$plugin_elf")" && pwd)/$(basename "$plugin_elf")"

mkdir -p "$here/out"
docker run --rm --platform linux/amd64 -e KIT_COMMIT="$kit_commit" -e TITLE="$title" \
  -v ps5themes-native-kit:/kit -v ps5themes-native-ccache:/root/.cache/ccache -v "$here/out:/out" \
  -v "$here/src:/app:ro" -v "$here/../src:/plugin:ro" -v "$here/assets:/assets:ro" -v "$plugin_elf:/payload.elf:ro" \
  ps5themes-native-build bash -euo pipefail -c '
    if [ ! -d /kit/hui/.git ]; then git clone -q https://github.com/BlackBearRevived/ps5-homebrew-ui /kit/hui; fi
    cd /kit/hui
    git fetch -q origin "$KIT_COMMIT" 2>/dev/null || true
    git checkout -q --force "$KIT_COMMIT" && git clean -qfdx -e .deps
    cp /app/main.cpp src/main.cpp
    cp -r /app/themes /app/screen src/
    cp /plugin/font.c /plugin/media.h src/screen/
    payload_sha=$(sha256sum /payload.elf | cut -c1-64)
    payload_version=$(grep -aom1 "PS5THEME-VERSION:[0-9]\.[0-9][0-9]:" /payload.elf | sed "s/.*:\([0-9]\)\.\([0-9][0-9]\):/\1\2/")
    [[ ${#payload_version} == 3 ]] || { echo "/payload.elf is not a build of ps5-theme"; exit 1; }
    printf "%s\n" "// Made by build.sh: the plugin this app carries (assets/payload/ps5-theme.elf)." "#pragma once" \
      "namespace themes {" "constexpr const char *kPayloadSha256 = \"$payload_sha\";" \
      "constexpr int kPayloadVersion = $((10#$payload_version));" "}" > src/themes/payload_pin.hpp
    # The heap is an anonymous mapping from the title'"'"'s flexible memory (448 MiB on 13.42: the kernel log'"'"'s FMEM
    # size at launch; pictures on the GPU are direct memory). Everything linked in allocates from it, the GL library
    # too, and a live preview has the console'"'"'s games and pictures list parsed, a font being made and a 2560-wide
    # picture (8.4 MB) arriving at once: 64 MiB ran out (1.4), so the kit'"'"'s 128.
    sed -i "s/#define HUI_HEAP_SIZE ([0-9]*u \* 1024u \* 1024u)/#define HUI_HEAP_SIZE (128u * 1024u * 1024u)/" src/runtime/app_heap.c
    grep -q "(128u \* 1024u" src/runtime/app_heap.c
    # The interface sounds play at their own pitch: the 3 % pitch jitter of the kit would put each one out of tune
    # by up to half a semitone.
    sed -i "s|const float jitter = 0.97f + 0.06f \* static_cast<float>(jitter_state_ >> 8) / 16777216.0f;|const float jitter = 1.0f;|" src/audio/cues.cpp
    grep -q "const float jitter = 1.0f;" src/audio/cues.cpp
    # Two faces, the interface sounds (from tools/make_presentation.js) and the app music; not the kit songs or
    # showcase artwork.
    find assets -mindepth 1 -maxdepth 1 ! -name fonts -exec rm -rf {} +
    mkdir -p assets/audio/sfx && cp -r /assets/sfx/glass assets/audio/sfx/glass
    mkdir -p assets/audio/music && cp /assets/music/*.ogg assets/audio/music/
    mkdir -p assets/payload && cp /payload.elf assets/payload/ps5-theme.elf
    find assets/fonts -type f ! -name "inter-regular.huifont" ! -name "inter-semibold.huifont" ! -name "Inter-LICENSE.txt" -delete
    # Theme names are people'"'"'s own: the kit'"'"'s larger glyph set (accented Latin, Greek, Cyrillic) instead of ASCII.
    clang++ -std=c++20 -O2 -w tools/font-baker/bake_font.cpp -o /tmp/bake_font
    /tmp/bake_font third_party/fonts/Inter-Regular.ttf assets/fonts/inter-regular.huifont 56 8 2048 european >/dev/null
    /tmp/bake_font third_party/fonts/Inter-SemiBold.ttf assets/fonts/inter-semibold.huifont 56 8 2048 european >/dev/null
    # The app'"'"'s own icon, picture (on the home screen and while it starts) and jingle (tools/make_presentation.js).
    cp /assets/icon0.png sce_sys/icon0.png
    cp /assets/pic0.dds sce_sys/pic0.dds
    cp /assets/pic0.dds sce_sys/pic1.dds
    cp /assets/snd0.at9 sce_sys/snd0.at9
    bash tools/validate-assets.sh
    TITLE_ID="$TITLE" APP_NAME="Themes App" CONTENT_SUFFIX=PS5THEMESAPP0001 make init
    make deps
    make app
    rm -rf "/out/$TITLE" /out/plain && mkdir -p /out/plain
    cp -r "dist/$TITLE" "/out/$TITLE"
    cp build/eboot.elf /out/plain/eboot.bin
    # Each sound in the package, and in the index the console reads them by.
    sfx="/out/$TITLE/assets/audio/sfx/glass"
    [[ $(sha256sum "/out/$TITLE/assets/payload/ps5-theme.elf" | cut -c1-64) == "$payload_sha" ]] ||
      { echo "the packaged plugin differs from the one built in"; exit 1; }
    echo "carries ps5-theme $payload_version ($payload_sha)"
    for cue in back error focus notify select tab toggle; do
      grep -qx "${cue}_01.wav" "$sfx/index.txt" && [[ -s $sfx/${cue}_01.wav ]] || { echo "missing sound: $cue"; exit 1; }
    done
    # The music, and in its index (the console lists no folder under /app0, so a song missing there never plays).
    for song in /assets/music/*.ogg; do
      grep -qx "${song##*/}" "/out/$TITLE/assets/audio/music/index.txt" || { echo "missing song: ${song##*/}"; exit 1; }
    done
  '
# The app's update, as a ps5-theme release carries it (PS5 Themes' src/software.c): only what an update replaces.
app_version=$(sed -n 's/.*kAppVersion = "\([0-9.]*\)".*/\1/p' "$here/src/screen/screen.hpp")
# And the whole folder, for a first install: PS5 Themes 2.07 or newer installs it by itself where ShadowMountPlus runs.
rm -f "$here/out/PS5ThemesApp-"*.zip "$here/out/Themes-App-"*.zip
(cd "$here/out" && zip -qrX "PS5ThemesApp-$app_version.zip" "$title/eboot.bin" "$title/assets" &&
  zip -qrX "Themes-App-$app_version-install.zip" "$title")
ls -l "$here/out/$title" "$here/out/$title/sce_sys" "$here/out/"*.zip
