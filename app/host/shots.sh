#!/usr/bin/env bash
# PS5 Themes app - builds host/shots.cpp on the PC and draws the screens. Runs inside the build image (build.sh
# shots), with the kit at /kit/hui, the app's src at /app, this folder at /host, the plugin's answers at /answers,
# the last build at /built and the pictures going to /shots.
set -euo pipefail
export K=/kit/hui
mkdir -p /tmp/o /tmp/fonts
clang++ -std=c++20 -O2 -w "$K/tools/font-baker/bake_font.cpp" -o /tmp/bake_font
/tmp/bake_font "$K/third_party/fonts/Inter-Regular.ttf" /tmp/fonts/inter-regular.huifont 56 8 2048 european >/dev/null
/tmp/bake_font "$K/third_party/fonts/Inter-SemiBold.ttf" /tmp/fonts/inter-semibold.huifont 56 8 2048 european >/dev/null

compile() {
  local f=$1 o
  o=/tmp/o/$(echo "$f" | tr / _).o
  if [[ $f == *.c ]]; then
    ccache clang -std=c11 -O2 -w -I"$K/src" -c "$f" -o "$o"
  else
    ccache clang++ -std=c++20 -O2 -Wall -Wextra -DGL_GLEXT_PROTOTYPES=1 -I/app -I"$K/src" -I"$K/host" -I"$K" \
      -c "$f" -o "$o"
  fi
}
export -f compile

# The kit without its console layer, entry point and demo content (and without app files an earlier build copied
# into it), then the app's own.
{ find "$K/src" \( -name '*.cpp' -o -name '*.c' \) ! -path "$K/src/platform/*" ! -path "$K/src/runtime/*" \
    ! -path "$K/src/app/*" ! -path "$K/src/demo/*" ! -path "$K/src/concepts/*" ! -path "$K/src/themes/*" \
    ! -path "$K/src/screen/*" ! -name main.cpp
  ls /app/themes/*.cpp /app/screen/*.cpp /host/shots.cpp "$K/host/platform_host.cpp" /plugin/font.c; } |
  xargs -P "$(nproc)" -I{} bash -c 'compile {}'
clang++ /tmp/o/*.o -o /tmp/shots -lEGL -lGL -lpthread
# The kit's shaders say GLSL 4.60; Ubuntu 24.04's llvmpipe offers 4.50 but runs them.
MESA_GL_VERSION_OVERRIDE=4.6 MESA_GLSL_VERSION_OVERRIDE=460 \
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe /tmp/shots /answers /tmp/fonts /shots \
  $( [[ -d /built/assets/audio/sfx ]] && echo /built/assets/audio/sfx ) # the last build's sounds, as packaged
