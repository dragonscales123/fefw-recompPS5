#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Links a PlayStation 5 title and writes its folder. After ps5/link-title.sh of the author's Fable II port.
#
#   link-title.sh CONFIG TARGET [objects, archives, -o PATH, other linker arguments]...
#
# runtime/cmake/compat.cmake makes this CMake's link rule for executables (NXRT_PS5_TITLE=ON). The link is PS5_Vulkan's recipe
# (tools/radv-link.sh there): RADV, the SDK's platform library in place of what libc does not give a title, the CRT; then ps5-native-tool turns
# the ELF into eboot.bin. TARGET gets the linked ELF with its symbols. CONFIG sets vulkan, sdk, dist, work, source, and title_<target>='ID|Name'.
set -euo pipefail
config=$1 target=$2
shift 2
# shellcheck source=/dev/null
source "$config"

objects=() archives=()
while (($#)); do
    case $1 in
        -o) target=$2; shift 2; continue ;;
        *.o | *.obj) objects+=("$1") ;;
        *.a) archives+=("$1") ;;
        -*) ;;          # the console's modules are all linked below; the rest is for a desktop linker
        *) echo "link-title.sh: ignoring '$1'" >&2 ;;
    esac
    shift
done
name=$(basename "$target")
entry="title_$name"
[[ -n ${!entry:-} ]] || { echo "link-title.sh: no title id for $name in $config" >&2; exit 2; }
title_id=${!entry%%|*} title_name=${!entry#*|}

archive=$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
tool=$vulkan/build/host/ps5-native-tool
native=$vulkan/tooling/native
for file in "$archive" "$tool" "$sdk/bin/prospero-lld" "$vulkan/tools/radv-link.sh" "$vulkan/runtime/libc.prx"; do
    [[ -e $file ]] || { echo "link-title.sh: missing $file (ps5/README.md)" >&2; exit 2; }
done
work=$work/$name
mkdir -p "$work/obj" "$work/stubs"
export PS5_CLANG=${PS5_CLANG:-clang-20}
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" "$@"; }
cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$work/obj/app_crt.o"
stub() {        # RADV's imports from modules the SDK has no stubs for
    cc -std=c11 -O2 -fPIC -c "$vulkan/$2" -o "$work/obj/$1.o"
    "$sdk/bin/prospero-lld" --shared -soname "$1.prx" -o "$work/stubs/$1.so" "$work/obj/$1.o"
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c

# The recipe writes a version script into the PS5_Vulkan checkout, which other ports share: give it a view of the checkout with a build
# folder of its own.
view=$work/vulkan
rm -rf "$view"
mkdir -p "$view/build"
for entry in "$vulkan"/* "$vulkan"/.deps; do
    [[ $(basename "$entry") == build ]] || ln -s "$entry" "$view/$(basename "$entry")"
done
# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$view" "$sdk" "$view/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a" || exit 2

# The SDK compiles with the large code model: one section per function in .ltext.*, more than an ELF header can count. A copy of the layout
# merges them.
ld=$work/ld
rm -rf "$ld"
mkdir -p "$ld"
sed -e 's/\*(\.text \.text\.\*)/*(.text .text.* .ltext .ltext.*)/' -e 's/\*(\.rodata \.rodata\.\*)/*(.rodata .rodata.* .lrodata .lrodata.*)/' \
    -e 's/\*(\.data \.data\.\*)/*(.data .data.* .ldata .ldata.*)/' -e 's/\*(\.bss \.bss\.\*)/*(.bss .bss.* .lbss .lbss.*)/' \
    "$native/ps5-pie.ld" > "$ld/ps5-pie.ld"
grep -q '\.ltext \.ltext\.\*' "$ld/ps5-pie.ld" || { echo "link-title.sh: the layout has no .text rule to extend" >&2; exit 2; }
cp "$vulkan/tooling/psbc/ps5-pie-unwind.ld" "$ld/"
echo 'PROVIDE_HIDDEN(__image_end = ADDR(.bss) + SIZEOF(.bss));' >> "$ld/ps5-pie-unwind.ld"

platform_symbols=$("$sdk/bin/llvm-nm" --defined-only "$sdk/target/lib/libps5platform.a" 2>/dev/null || true)
local_names=(pathconf ffs tempnam timegm backtrace_symbols fork setsid isatty)      # runtime/compat/ps5/title.cpp
for f in getcwd realpath; do
    if grep -q " T ps5_$f$" <<<"$platform_symbols" && [[ " ${radv_link_flags[*]} " != *" --defsym=$f=ps5_$f "* ]]; then
        radv_link_flags+=("--defsym=$f=ps5_$f")
        local_names+=("$f")
    fi
done
{ printf '{\n    local:\n'; printf '        %s;\n' "${local_names[@]}"; printf '};\n'; } > "$work/local.map"

elf=$work/title.elf
"$sdk/bin/prospero-lld" -T "$ld/ps5-pie-unwind.ld" -L "$ld" --eh-frame-hdr --error-limit=0 "${radv_link_flags[@]}" \
    --wrap=exit --wrap=_exit --wrap=_Exit --version-script "$work/local.map" --version-script "$native/app-symbols.map" --exclude-libs=ALL \
    --no-dependent-libraries -e _start -o "$elf" "$work/obj/app_crt.o" "${objects[@]}" --start-group "${archives[@]}" --end-group \
    "$work/stubs/libSceAgc.so" "$work/stubs/libSceAgcDriver.so" "${radv_link_inputs[@]}" --as-needed "$sdk"/target/lib/*.so

# An import no loaded module exports is null on the console: refuse it here.
missing=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for lib in "$sdk"/target/lib/*.so "$work"/stubs/*.so; do
        case ${lib##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$sdk/bin/llvm-nm" -D --defined-only "$lib" 2>/dev/null | awk '{ print $NF }'
    done | sort -u))
[[ -z $missing ]] || { echo "link-title.sh: no module a title loads exports: ${missing//$'\n'/ }" >&2; exit 1; }

"$tool" link --in "$elf" --out "$work/eboot.elf" --stub-dir "$sdk/target/lib" --stub "$work/stubs/libSceAgc.so" \
    --stub "$work/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 --companion-sdk 0x08050001 --file-name eboot.elf
app=$dist/$title_id
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$work/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
python3 - "$source/ps5/sce_sys/param.json" "$app/sce_sys/param.json" "$title_id" "$title_name" <<'PY'
import json, sys
template, out, title_id, name = sys.argv[1:]
param = json.load(open(template))
param["titleId"] = title_id
param["conceptId"] = title_id[4:]
param["contentId"] = f"UP9000-{title_id}_00-FEFWRECOMPPS5000"
param["localizedParameters"]["en-US"]["titleName"] = name
json.dump(param, open(out, "w"), indent=2)
PY
cp "$source/ps5/sce_sys/icon0.png" "$app/sce_sys/icon0.png"
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/libc.prx"
cp "$elf" "$target"
echo "$title_id: $app"
