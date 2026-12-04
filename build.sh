#!/bin/sh
set -e
ROOT="$(cd "$(dirname "$0")" && pwd)"
TC="${NBT_TC:-$ROOT/../nbt-toolchain}"
OUT="$ROOT/out"
[ -x "$TC/qcc.sh" ] || { echo "toolchain not found: $TC (set NBT_TC)"; exit 1; }
mkdir -p "$OUT"

daemon() {
    cd "$ROOT/daemon"
    "$TC/qcc.sh" -O2 -msse2 -g -fno-exceptions -fno-rtti -I "$TC/ffmpeg" -I . -o "$OUT/cpd.debug" cpd.cpp \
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

hmi_test() {
    HMI="${NBT_HMI_BIN:-$ROOT/../hmix/HmiMain3D.bin}"
    [ -f "$HMI" ] || { echo "hmi calls: skipped, no unpacked HmiMain3D (set NBT_HMI_BIN)"; return 0; }
    T="$OUT/hmi_calls"
    rm -rf "$T" && mkdir -p "$T"
    awk '/^namespace hmi \{/{p=1;next} /^#else/{p=0} p&&!/^#ifdef __QNXNTO__/{print}' "$ROOT/plugin/src/carplay_hold_plugin.cpp" > "$T/hmi_block.inc"
    g++ -m32 -O1 -w -nostdlib -static -ffreestanding -fno-exceptions -fno-rtti -fno-pie -no-pie -fno-stack-protector \
        -fno-asynchronous-unwind-tables -Wl,-Ttext-segment=0x40000000 -I "$T" "-DHMI_BIN=\"$HMI\"" -o "$T/hmi_calls" "$ROOT/plugin/test/hmi_calls.cpp"
    "$T/hmi_calls"
}

daemon_test() {
    g++ -O1 -Wall -o "$OUT/amix_test" "$ROOT/daemon/test/amix_test.cpp"
    "$OUT/amix_test"
}

case "$1" in
    daemon) daemon ;;
    plugin) plugin ;;
    test) daemon_test; hmi_test; plugin_test ;;
    all) daemon; plugin ;;
    *) echo "usage: $0 daemon|plugin|test|all"; exit 1 ;;
esac
