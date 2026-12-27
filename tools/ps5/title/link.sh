#!/usr/bin/env bash
# Links a PS5 title's program (toolchain.cmake's link rule): link.sh <PS5_Vulkan> <output> <objects and libraries...>
# By PS5_Vulkan's recipe for a large C++ title (its tools/radv-link.sh: the C library's gaps, the heap and the threads' stacks in
# direct memory, and the Vulkan driver, RADV, linked in); its ps5-native-tool then makes the console's executable.
set -euo pipefail
root=$1 output=$2
shift 2
sdk=$root/.deps/native/ps5-payload-sdk
sdl=${RAC2_PS5_SDL:-$(dirname "$root")/sdl3}  # (SDL3 with the drivers of tools/ps5/title/sdl)
native=$root/tooling/native
tool=$root/build/runtime-shim/ps5-native-tool
work=$output.link
rm -rf "$work"
mkdir -p "$work/res/lib/linux"

inputs=()
for a in "$@"; do
    case $a in
        -lc | -lm | -lpthread | -ldl | -lrt | -pthread) ;;  # (the console's own modules: the stubs below)
        -Wl,*) IFS=, read -r -a flags <<<"${a#-Wl,}"; inputs+=("${flags[@]}") ;;
        -l* | -L* | --start-group | --end-group | --whole-archive | --no-whole-archive) inputs+=("$a") ;;
        -*) ;;
        *) inputs+=("$a") ;;
    esac
done

clang=${PS5_CLANG:-$("${LLVM_CONFIG:-llvm-config}" --bindir)/clang}
cc() { PS5_CLANG=$clang PS5_PAYLOAD_SDK=$sdk sh "$root/tooling/prospero-clang18" "$@"; }
for unit in app_crt app_cpp_runtime; do
    cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/$unit.cpp" -o "$work/$unit.o"
done
for unit in gaps ps5_log ps5_triggers ps5_emutls; do cc -std=gnu11 -O2 -fno-builtin -fvisibility=hidden -c "$(dirname "$0")/$unit.c" -o "$work/$unit.o"; done

# The recipe takes __emutls_get_address from the host's x86-64 compiler-rt, which macOS and ARM hosts lack: the SDK's own instead,
# where the recipe looks for it.
(cd "$work" && "$sdk/bin/prospero-ar" x "$sdk/target/lib/libc.a" emutls.o)
"$sdk/bin/prospero-ar" rcs "$work/res/lib/linux/libclang_rt.builtins-x86_64.a" "$work/emutls.o"
printf '#!/bin/sh\necho "%s"\n' "$work/res" >"$work/clang"
chmod +x "$work/clang"
# shellcheck source=/dev/null
source "$root/tools/radv-link.sh"
PS5_CLANG=$work/clang radv_link_recipe "$root" "$sdk" "$root/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a"

# The Vulkan functions called by name (there is no loader): vk_calls.py
objects=()
for i in "${inputs[@]}"; do case $i in *.o | *.a) objects+=("$i") ;; esac; done
"$sdk/bin/prospero-nm" -u "${objects[@]}" 2>/dev/null | awk '$NF ~ /^vk[A-Z]/ { print $NF }' | sort -u >"$work/vk_names"
python3 "$(dirname "$0")/vk_calls.py" <"$work/vk_names" >"$work/vk_calls.c"
cc -O2 -c "$work/vk_calls.c" -o "$work/vk_calls.o"

# AGC, the GPU's interface, is in system modules the SDK has no stub of: PS5_Vulkan's, which only name the imports
stubs=()
for m in libSceAgc:agc libSceAgcDriver:agc_driver; do
    cc -std=c11 -O2 -fPIC -c "$root/vendor/ps5/sdk/stubs/${m#*:}_canary_link_stub.c" -o "$work/${m%:*}.o"
    "$sdk/bin/prospero-lld" --shared -soname "${m%:*}.prx" -o "$work/${m%:*}.so" "$work/${m%:*}.o"
    stubs+=("$work/${m%:*}.so")
done

gaps=(isatty link symlink readlink pathconf fork vfork setsid mkstemp)
{ printf '{ local:'; printf ' %s;' "${gaps[@]}"; printf ' __wrap_*; };\n'; } >"$work/gaps.map"
gap_flags=(--version-script "$work/gaps.map")
for g in "${gaps[@]}"; do gap_flags+=("--defsym=$g=rac2_gap_$g"); done

# The log written by a thread (ps5_log.c)
for g in vfprintf fprintf vprintf printf fwrite fputs fputc putc putchar puts perror; do gap_flags+=("--wrap=$g"); done

"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    "${gap_flags[@]}" --no-dynamic-linker \
    --version-script "$native/app-symbols.map" --exclude-libs=ALL -e _start -o "$work/pie.elf" \
    "$work/app_crt.o" "$work/app_cpp_runtime.o" "$work/gaps.o" "$work/ps5_log.o" "$work/ps5_triggers.o" "$work/ps5_emutls.o" "$work/vk_calls.o" --start-group "${inputs[@]}" "$sdl/lib/libps5sdl.a" --end-group \
    "${stubs[@]}" "${radv_link_inputs[@]}" --as-needed "$sdk"/target/lib/*.so

# An import that only a module no title loads would give (libkernel_sys, the browser's) is null on the console and stops the
# program at its first call: refused here.
names() { "$sdk/bin/prospero-nm" -D "$1" "$2" | awk '{ print $NF }' | LC_ALL=C sort -u; }
for m in libkernel libSceLibcInternal libSceVideoOut libSceSystemService libSceAudioOut libScePad libSceUserService; do
    names --defined-only "$sdk/target/lib/$m.so"
done >"$work/given.all"
for m in "${stubs[@]}"; do names --defined-only "$m"; done >>"$work/given.all"
LC_ALL=C sort -u "$work/given.all" >"$work/given"
missing=$(names --undefined-only "$work/pie.elf" | LC_ALL=C comm -23 - "$work/given")
[ -z "$missing" ] || { echo "no module of a title gives:" $missing >&2; exit 1; }

"$tool" link --in "$work/pie.elf" --out "$output" --stub-dir "$sdk/target/lib" --stub "${stubs[0]}" --stub "${stubs[1]}" \
    --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
