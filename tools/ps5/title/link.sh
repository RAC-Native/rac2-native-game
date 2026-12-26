#!/usr/bin/env bash
# Links a PS5 title's program (toolchain.cmake's link rule): link.sh <PS5_Vulkan> <output> <objects and libraries...>
# By PS5_Vulkan's recipe for a large C++ title (its tools/radv-link.sh: the C library's gaps, the heap and the threads' stacks in
# direct memory), with nothing in the Vulkan driver's place; its ps5-native-tool then makes the console's executable.
set -euo pipefail
root=$1 output=$2
shift 2
sdk=$root/.deps/native/ps5-payload-sdk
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
cc -O2 -c "$(dirname "$0")/gaps.c" -o "$work/gaps.o"

# The recipe takes __emutls_get_address from the host's x86-64 compiler-rt, which macOS and ARM hosts lack: the SDK's own instead,
# where the recipe looks for it.
(cd "$work" && "$sdk/bin/prospero-ar" x "$sdk/target/lib/libc.a" emutls.o)
"$sdk/bin/prospero-ar" rcs "$work/res/lib/linux/libclang_rt.builtins-x86_64.a" "$work/emutls.o"
"$sdk/bin/prospero-ar" rcs "$work/nothing.a"
printf '#!/bin/sh\necho "%s"\n' "$work/res" >"$work/clang"
chmod +x "$work/clang"
# shellcheck source=/dev/null
source "$root/tools/radv-link.sh"
PS5_CLANG=$work/clang radv_link_recipe "$root" "$sdk" "$work/nothing.a"

gaps=(link symlink readlink pathconf vfork setsid)
{ printf '{ local:'; printf ' %s;' "${gaps[@]}"; printf ' };\n'; } >"$work/gaps.map"
gap_flags=(--version-script "$work/gaps.map")
for g in "${gaps[@]}"; do gap_flags+=("--defsym=$g=rac2_gap_$g"); done

"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    "${gap_flags[@]}" --no-dynamic-linker \
    --version-script "$native/app-symbols.map" --exclude-libs=ALL -e _start -o "$work/pie.elf" \
    "$work/app_crt.o" "$work/app_cpp_runtime.o" "$work/gaps.o" --start-group "${inputs[@]}" --end-group \
    "${radv_link_inputs[@]}" --as-needed "$sdk"/target/lib/*.so

# An import that only a module no title loads would give (libkernel_sys, the browser's) is null on the console and stops the
# program at its first call: refused here.
names() { "$sdk/bin/prospero-nm" -D "$1" "$2" | awk '{ print $NF }' | LC_ALL=C sort -u; }
for m in libkernel libSceLibcInternal libSceVideoOut libSceSystemService; do names --defined-only "$sdk/target/lib/$m.so"; done | LC_ALL=C sort -u >"$work/given"
missing=$(names --undefined-only "$work/pie.elf" | LC_ALL=C comm -23 - "$work/given")
[ -z "$missing" ] || { echo "no module of a title gives:" $missing >&2; exit 1; }

"$tool" link --in "$work/pie.elf" --out "$output" --stub-dir "$sdk/target/lib" \
    --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
