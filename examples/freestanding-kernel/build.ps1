param(
    [string] $CMake = "cmake.exe",
    [string] $Compiler = "$PSScriptRoot\..\..\build\Debug\zp.exe",
    [string] $Clang = "C:\Program Files\LLVM\bin\clang.exe",
    [string] $Limine = "$PSScriptRoot\limine\limine-binary\limine-tool-windows-x86\limine.exe",
    [string] $Xorriso = "C:\msys64\usr\bin\xorriso.exe",
    [string] $Qemu = "C:\Program Files\qemu\qemu-system-x86_64.exe",
    [string] $Uefi = "C:\Program Files\qemu\share\edk2-x86_64-code.fd",
    [switch] $BuildCompiler
)

$ErrorActionPreference = "Stop"

foreach ($tool in @($Clang, $Xorriso, $Qemu, $Uefi)) {
    if (-not (Test-Path $tool -PathType Leaf)) {
        throw "Required boot tool not found: $tool"
    }
}
if ($BuildCompiler) {
    if (-not (Get-Command $CMake -ErrorAction SilentlyContinue)) {
        throw "Required CMake executable not found: $CMake"
    }

    & $CMake --build "$PSScriptRoot\..\..\build" --config Debug --target zp
    if ($LASTEXITCODE -ne 0) { throw "Z+ compiler build failed: $LASTEXITCODE" }
}
if (-not (Test-Path $Compiler -PathType Leaf)) {
    throw "Z+ compiler executable not found: $Compiler"
}

$LimineBinaryRoot = "$PSScriptRoot\limine\limine-binary"
if (-not (Test-Path "$LimineBinaryRoot\limine-tool-windows-x86\limine.exe")) {
    New-Item -ItemType Directory -Force "$PSScriptRoot\limine" | Out-Null
    $LimineZip = "$PSScriptRoot\limine-binary.zip"
    & curl.exe -L "https://github.com/Limine-Bootloader/Limine/releases/download/v12.12.0/limine-binary.zip" -o $LimineZip
    if ($LASTEXITCODE -ne 0) { throw "Limine download failed: $LASTEXITCODE" }
    & tar.exe -xf $LimineZip -C "$PSScriptRoot\limine"
    if ($LASTEXITCODE -ne 0) { throw "Limine extraction failed: $LASTEXITCODE" }
}

& $Compiler build "$PSScriptRoot\kernel.zp" `
    --target x86_64-freestanding --emit-obj `
    -o "$PSScriptRoot\kernel.o"
if ($LASTEXITCODE -ne 0) { throw "Z+ kernel compilation failed: $LASTEXITCODE" }

& $Clang --target=x86_64-unknown-none-elf -fno-pic `
    -c "$PSScriptRoot\limine_entry.S" `
    -o "$PSScriptRoot\limine_entry.o"
if ($LASTEXITCODE -ne 0) { throw "Limine entry assembly failed: $LASTEXITCODE" }

& $Compiler link "$PSScriptRoot\kernel.o" "$PSScriptRoot\limine_entry.o" `
    -o "$PSScriptRoot\kernel.elf" `
    --target x86_64-freestanding `
    --entry _start `
    --linker-script "$PSScriptRoot\kernel.ld"
if ($LASTEXITCODE -ne 0) { throw "Z+ kernel ELF linking failed: $LASTEXITCODE" }

$isoRoot = "$PSScriptRoot\iso_root"
New-Item -ItemType Directory -Force "$isoRoot\EFI\BOOT" | Out-Null
Copy-Item "$PSScriptRoot\kernel.elf" "$isoRoot\kernel.elf" -Force
Copy-Item "$PSScriptRoot\limine.conf" "$isoRoot\limine.conf" -Force
Copy-Item "$LimineBinaryRoot\limine-bios.sys" "$isoRoot\limine-bios.sys" -Force
Copy-Item "$LimineBinaryRoot\limine-bios-cd.bin" "$isoRoot\limine-bios-cd.bin" -Force
Copy-Item "$LimineBinaryRoot\limine-uefi-cd.bin" "$isoRoot\limine-uefi-cd.bin" -Force
Copy-Item "$LimineBinaryRoot\BOOTX64.EFI" "$isoRoot\EFI\BOOT\BOOTX64.EFI" -Force

$Cygpath = Join-Path (Split-Path $Xorriso) "cygpath.exe"
if (-not (Test-Path $Cygpath -PathType Leaf)) {
    throw "MSYS cygpath.exe not found beside xorriso: $Cygpath"
}
$isoPath = & $Cygpath -u "$PSScriptRoot\zplus-kernel.iso"
if ($LASTEXITCODE -ne 0) { throw "Could not convert ISO output path: $LASTEXITCODE" }
$isoRootPath = & $Cygpath -u $isoRoot
if ($LASTEXITCODE -ne 0) { throw "Could not convert ISO source path: $LASTEXITCODE" }

& $Xorriso -as mkisofs `
    -b limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table `
    --efi-boot limine-uefi-cd.bin -efi-boot-part --efi-boot-image `
    -o $isoPath $isoRootPath
if ($LASTEXITCODE -ne 0) { throw "ISO creation failed: $LASTEXITCODE" }

& $Limine bios-install "$PSScriptRoot\zplus-kernel.iso"
if ($LASTEXITCODE -ne 0) { throw "Limine BIOS installation failed: $LASTEXITCODE" }

& "$PSScriptRoot\run-qemu.ps1" `
    -Qemu $Qemu `
    -Iso "$PSScriptRoot\zplus-kernel.iso" `
    -Uefi $Uefi
if ($LASTEXITCODE -ne 0) { throw "QEMU boot verification failed: $LASTEXITCODE" }
