#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
source_dir=$(CDPATH= cd -- "$script_dir/.." && pwd)
build_dir=${1:-"$source_dir/build-debian"}
mkdir -p "$build_dir"
build_dir=$(CDPATH= cd -- "$build_dir" && pwd)

cmake -S "$source_dir" -B "$build_dir" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DZPLUS_RELEASE_BIN_DIR="$build_dir/release-bin"
cmake --build "$build_dir" --config Release --parallel

if [ "$(dpkg --print-architecture)" != "amd64" ]; then
    printf 'This packaging script targets amd64 only.\n' >&2
    exit 1
fi

multiarch=$(dpkg-architecture -qDEB_HOST_MULTIARCH)
package_dir="$build_dir/package"
mkdir -p "$package_dir"
stage=$(mktemp -d "${TMPDIR:-/tmp}/zplus-deb-stage.XXXXXX")
control_dir=$(mktemp -d "${TMPDIR:-/tmp}/zplus-deb-control.XXXXXX")
trap 'rm -rf "$stage" "$control_dir"' EXIT

for executable in zp zpm zpbuild zbuild; do
    source_file="$build_dir/$executable"
    if [ ! -x "$source_file" ]; then
        printf 'Missing Release executable: %s\n' "$source_file" >&2
        exit 1
    fi
    install -Dm755 "$source_file" "$stage/usr/bin/$executable"
done

runtime_dir="$stage/usr/lib/$multiarch/zplus"
for runtime in libzplus_input_runtime.so libzplus_graphics_runtime.so \
    libzaudio_runtime.so libzphysics_runtime.so; do
    source_file="$build_dir/$runtime"
    if [ ! -f "$source_file" ]; then
        printf 'Missing Release runtime: %s\n' "$source_file" >&2
        exit 1
    fi
    install -Dm755 "$source_file" "$runtime_dir/$runtime"
done

mkdir -p "$stage/usr/share/zplus/stdlib" "$stage/usr/share/zplus/zbuild-templates"
cp -a "$source_dir/stdlib/." "$stage/usr/share/zplus/stdlib/"
cp -a "$source_dir/zpbuild/templates/." "$stage/usr/share/zplus/zbuild-templates/"
install -Dm644 "$source_dir/README.md" "$stage/usr/share/doc/zplus/README.md"
install -m644 "$source_dir/LICENSE" "$stage/usr/share/doc/zplus/LICENSE"
install -m644 "$source_dir/LICENSE-HEADER.txt" "$stage/usr/share/doc/zplus/LICENSE-HEADER.txt"
install -m644 "$source_dir/NOTICE" "$stage/usr/share/doc/zplus/NOTICE"
install -m644 "$source_dir/docs/LINUX_INSTALLER.md" "$stage/usr/share/doc/zplus/LINUX_INSTALLER.md"

mkdir -p "$control_dir/debian"
printf '%s\n' \
    'Source: zplus' \
    'Section: devel' \
    'Priority: optional' \
    'Maintainer: MiroXdev0 <miroxdev2026@gmail.com>' \
    '' \
    'Package: zplus' \
    'Architecture: any' \
    'Description: Z+ programming language toolchain' \
    ' Z+ compiler, standard library, ZPM, and ZPBuild.' \
    > "$control_dir/debian/control"
previous_dir=$PWD
cd "$control_dir"
dpkg-shlibdeps -S"$stage" -O"$control_dir/shlibdeps" --package=zplus \
    -e "$stage/usr/bin/zp" \
    -e "$stage/usr/bin/zpm" \
    -e "$stage/usr/bin/zpbuild" \
    -e "$stage/usr/bin/zbuild" \
    -e "$runtime_dir/libzplus_input_runtime.so" \
    -e "$runtime_dir/libzplus_graphics_runtime.so" \
    -e "$runtime_dir/libzaudio_runtime.so" \
    -e "$runtime_dir/libzphysics_runtime.so"
cd "$previous_dir"
shlib_dependencies=$(sed -n 's/^shlibs:Depends=//p' "$control_dir/shlibdeps")
if [ -z "$shlib_dependencies" ]; then
    printf 'dpkg-shlibdeps did not produce runtime dependencies.\n' >&2
    exit 1
fi

source_date_epoch=${SOURCE_DATE_EPOCH:-$(git -C "$source_dir" log -1 --format=%ct)}
if [ -z "$source_date_epoch" ]; then
    printf 'Set SOURCE_DATE_EPOCH or build from a Git checkout.\n' >&2
    exit 1
fi
export SOURCE_DATE_EPOCH="$source_date_epoch"
find "$stage" -type d -exec chmod 755 {} +
find "$stage" -type f -exec chmod 644 {} +
chmod 755 "$stage/usr/bin/"*
chmod 755 "$runtime_dir/"*
find "$stage" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +

mkdir -p "$stage/DEBIAN"
printf '%s\n' \
    'Package: zplus' \
    'Version: 1.4.0' \
    'Section: devel' \
    'Priority: optional' \
    'Architecture: amd64' \
    'Maintainer: MiroXdev0 <miroxdev2026@gmail.com>' \
    "Depends: binutils, $shlib_dependencies" \
    'Homepage: https://github.com/MiroXdev0/ZPlus' \
    'Description: Z+ programming language toolchain' \
    ' Z+ compiler, standard library, ZPM, and ZPBuild.' \
    ' Supports interpreted and native x86-64 Linux programs.' \
    > "$stage/DEBIAN/control"
chmod 644 "$stage/DEBIAN/control"

package="$package_dir/zplus_1.4.0_amd64.deb"
dpkg-deb --build --root-owner-group "$stage" "$package"

dpkg-deb --info "$package"
printf '\nPackage contents:\n'
contents=$(dpkg-deb --contents "$package")
printf '%s\n' "$contents"
if printf '%s\n' "$contents" | grep -Eq '\./usr/(include/|lib/[^/]+/cmake/|share/doc/ZPlus/)'; then
    printf 'Package contains unexpected development files.\n' >&2
    exit 1
fi
printf '\nPackage created: %s\n' "$package"