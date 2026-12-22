# Debian Package

The Linux release package is a native amd64 Debian package. A dedicated script builds or consumes Release artifacts, stages only Z+ runtime files, generates Debian metadata from ELF dependencies, and creates the `.deb`. It does not install files into system locations.

## Build

From the repository root, run:

```sh
scripts/build_debian_package.sh
```

The default build directory is `build-debian`. An alternate build directory can be passed as the first argument. The package is written to `<build-directory>/package/zplus_1.4.0_amd64.deb`. The first configure may fetch the project's pinned CMake dependencies and therefore requires network access.

The package uses CMake's `Release` configuration and `/usr` installation layout. `dpkg-shlibdeps` derives shared-library dependencies from the built ELF files; `binutils` is also declared because native compilation invokes the system `ld` linker. Inspect the generated metadata with `dpkg-deb --info` before distribution.

## Install and remove

```sh
sudo apt install ./build-debian/package/zplus_1.4.0_amd64.deb
zp version
zpm --version
zpbuild --version
sudo apt remove zplus
```

The package owns only its executables, private runtime libraries, standard-library modules, built-in ZPBuild templates, and documentation. It does not install maintainer scripts or manage user projects, packages, caches, or configuration.

## Installed files

- Commands: `/usr/bin/zp`, `/usr/bin/zpm`, `/usr/bin/zpbuild`, and `/usr/bin/zbuild`.
- Private shared runtimes: `/usr/lib/<multiarch>/zplus/`.
- Standard library: `/usr/share/zplus/stdlib/`.
- Built-in templates: `/usr/share/zplus/zbuild-templates/`.
- License and documentation: `/usr/share/doc/zplus/`.

The compiler still supports `ZPLUS_STDLIB_PATH` as an explicit override. Otherwise it checks beside itself (for build-tree use), then the compiled installation data path. ZPBuild similarly checks an adjacent template directory before its compiled installation data path. During native builds, the compiler first searches beside itself for runtime libraries and then under the installed private library directory; generated executables keep their runtime libraries beside their output and use `$ORIGIN`.

## Compatibility status

The tested build host is Kali GNU/Linux Rolling 2026.3 (`amd64`, glibc 2.43). Its generated package currently requires `libc6 (>= 2.43)`, `libstdc++6 (>= 14)`, and `libcurl4t64`; the `zp` and physics runtime ELF files reference `sqrtf` and `remainderf` at `GLIBC_2.43`. Debian 12 and Debian 13 compatibility is therefore not claimed. Build and install testing on those distributions has not been performed; supporting them requires building against an older compatible sysroot or toolchain.