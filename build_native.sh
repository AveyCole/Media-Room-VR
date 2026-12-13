#!/usr/bin/env bash
set -e
NDK="${ANDROID_NDK:?Set ANDROID_NDK to a Linux Android NDK installation}"
CC="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang"
GLUE="$NDK/sources/android/native_app_glue"
ROOT="$(cd "$(dirname "$0")" && pwd)"
OUT="$ROOT/build/lib/arm64-v8a"
mkdir -p "$OUT"

echo "== Compiling libmediaroom.so (arm64-v8a) =="
"$CC" -shared -fPIC -O2 -Wall -Wextra \
  -I"$ROOT/src" \
  -I"$ROOT/third_party/openxr/include" \
  -I"$GLUE" \
  "$ROOT/src/main.c" \
  "$ROOT/src/gfx.c" \
  "$ROOT/src/canvas.c" \
  "$ROOT/src/room.c" \
  "$ROOT/src/world.c" \
  "$ROOT/src/bridge.c" \
  "$ROOT/src/sfx.c" \
  "$GLUE/android_native_app_glue.c" \
  -L"$ROOT/third_party/openxr/lib/arm64-v8a" \
  -lopenxr_loader -lEGL -lGLESv3 -landroid -llog -laaudio -lm \
  -Wl,-u,ANativeActivity_onCreate \
  -o "$OUT/libmediaroom.so"

ls -lh "$OUT/libmediaroom.so"
