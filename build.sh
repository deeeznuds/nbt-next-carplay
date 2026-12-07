#!/bin/sh
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
TC="${NBT_TC:-$ROOT/../nbt-toolchain}"
OUT="$ROOT/out"
[ -x "$TC/qcc.sh" ] || { echo "toolchain not found: $TC (set NBT_TC)"; exit 1; }
mkdir -p "$OUT"

daemon() {
    cd "$ROOT/daemon"
    SPX="$OUT/speexdsp"
    rm -rf "$SPX" && mkdir -p "$SPX"
    for f in fftwrap filterbank kiss_fft kiss_fftr mdf preprocess; do
        "$TC/qcc.sh" -c -O2 -msse2 -DHAVE_CONFIG_H -I speexdsp -o "$SPX/$f.o" "speexdsp/$f.c"
    done
    "$TC/qcc.sh" -O2 -msse2 -g -fno-exceptions -fno-rtti -I "$TC/ffmpeg" -I . -o "$OUT/cpd.debug" cpd.cpp "$SPX"/*.o \
        "$TC/ffmpeg/libavcodec/libavcodec.a" "$TC/ffmpeg/libavutil/libavutil.a" \
        "$TC/wal/libwal_nvidia.so" "$TC/wal/libKD.so" "$TC/wal/libGLESv2_CM.so" "$TC/wal/libEGL.so" \
        -lusbdi -lm -Wl,--unresolved-symbols=ignore-in-shared-libs
    strip -o "$OUT/cpd" "$OUT/cpd.debug"
    echo "built: $OUT/cpd"
}

plugin() {
    P="$OUT/plugin"
    rm -rf "$P" && mkdir -p "$P"
    "$TC/qcc.sh" -shared -fPIC -O2 -fno-exceptions -fno-rtti -o "$P/libNbtCarPlay.so" "$ROOT/plugin/src/carplay_hold_plugin.cpp" \
        "$TC/hmi-stubs/libAppFramework.A.so" "$TC/hmi-stubs/libCoreFramework.A.so" "$TC/sdk/qnx6/x86/lib/libcpp-ne.so.4" \
        -Wl,--unresolved-symbols=ignore-all
    cp "$ROOT/plugin/pkg/NbtCarPlay.manifest" "$ROOT/plugin/pkg/NbtCarPlay.xml" "$ROOT/plugin/pkg/NbtCarPlay_ALL_Images.zip" "$P/"
    (cd "$ROOT/plugin/texts" && python3 -m zipfile -c "$P/NbtCarPlay_ALL_Texts.zip" *.txt)
    (cd "$P" && tar cf "$OUT/NbtCarPlay.tar" NbtCarPlay.manifest NbtCarPlay.xml NbtCarPlay_ALL_Images.zip NbtCarPlay_ALL_Texts.zip libNbtCarPlay.so)
    echo "built: $OUT/NbtCarPlay.tar"
}

plugin_test() {
    mkdir -p /dev/shmem
    sed '/typedef char InfoSize/d' "$ROOT/plugin/src/carplay_hold_plugin.cpp" > "$OUT/plugin_host.cpp"
    g++ -O1 -w -rdynamic -o "$OUT/plugin_test" "$ROOT/plugin/test/harness.cpp" "$OUT/plugin_host.cpp" -lpthread -ldl
    "$OUT/plugin_test"
}

daemon_test() {
    g++ -O1 -Wall -o "$OUT/amix_test" "$ROOT/daemon/test/amix_test.cpp"
    "$OUT/amix_test"
    g++ -O2 -Wall -o "$OUT/ares_test" "$ROOT/daemon/test/ares_test.cpp"
    "$OUT/ares_test"
    g++ -O2 -Wall -o "$OUT/amic_test" "$ROOT/daemon/test/amic_test.cpp"
    "$OUT/amic_test"
    mkdir -p "$OUT/speexdsp_host"
    for f in fftwrap filterbank kiss_fft kiss_fftr mdf preprocess; do
        gcc -c -O2 -w -DHAVE_CONFIG_H -I "$ROOT/daemon/speexdsp" -o "$OUT/speexdsp_host/$f.o" "$ROOT/daemon/speexdsp/$f.c"
    done
    g++ -O2 -w -I "$ROOT/daemon/speexdsp" -I "$ROOT/daemon" -o "$OUT/aec_test" "$ROOT/daemon/test/aec_test.cpp" "$OUT/speexdsp_host"/*.o -lm -lpthread
    "$OUT/aec_test"
    g++ -O1 -Wall -o "$OUT/adapter_test" "$ROOT/daemon/test/adapter_test.cpp"
    "$OUT/adapter_test"
}

case "$1" in
    daemon) daemon ;;
    plugin) plugin ;;
    test) daemon_test; plugin_test ;;
    all) daemon; plugin ;;
    *) echo "usage: $0 daemon|plugin|test|all"; exit 1 ;;
esac
