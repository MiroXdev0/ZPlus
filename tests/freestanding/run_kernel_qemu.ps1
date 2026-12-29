param(
    [Parameter(Mandatory = $true)]
    [string] $Compiler,
    [Parameter(Mandatory = $true)]
    [string] $SourceDir,
    [Parameter(Mandatory = $true)]
    [string] $WorkDir,
    [Parameter(Mandatory = $true)]
    [string] $Linker,
    [Parameter(Mandatory = $true)]
    [string] $Clang,
    [Parameter(Mandatory = $true)]
    [string] $Xorriso,
    [Parameter(Mandatory = $true)]
    [string] $Qemu,
    [Parameter(Mandatory = $true)]
    [string] $Uefi
)

$ErrorActionPreference = "Stop"
$env:ZPLUS_STDLIB_PATH = Join-Path $SourceDir "stdlib"

$limineRoot = Join-Path $SourceDir "examples\freestanding-kernel\limine"
$limineBinaryRoot = Join-Path $limineRoot "limine-binary"
$limine = Join-Path $limineBinaryRoot "limine-tool-windows-x86\limine.exe"
$sourceKernel = Join-Path $SourceDir "examples\freestanding-kernel"
$isoRoot = Join-Path $WorkDir "iso_root"
$compilerObject = Join-Path $WorkDir "kernel-style.o"
$externalObject = Join-Path $WorkDir "external-c.o"
$entryObject = Join-Path $WorkDir "limine-entry.o"
$kernel = Join-Path $WorkDir "kernel.elf"
$iso = Join-Path $WorkDir "kernel-test.iso"
$cygpath = Join-Path (Split-Path $Xorriso) "cygpath.exe"

foreach ($tool in @($Compiler, $Linker, $Clang, $Xorriso, $cygpath, $Qemu, $Uefi, $Limine)) {
    if (-not (Test-Path $tool -PathType Leaf)) {
        throw "Required freestanding boot tool not found: $tool"
    }
}

New-Item -ItemType Directory -Force -Path "$isoRoot\EFI\BOOT" | Out-Null

& $Compiler build (Join-Path $SourceDir "tests\freestanding\kernel_style.zp") `
    --target x86_64-freestanding --emit-obj -o $compilerObject
if ($LASTEXITCODE -ne 0) { throw "Z+ kernel compilation failed: $LASTEXITCODE" }

& $Clang --target=x86_64-unknown-none-elf -ffreestanding -fno-pic `
    -fno-stack-protector -fno-asynchronous-unwind-tables `
    -c (Join-Path $SourceDir "tests\freestanding\external.c") -o $externalObject
if ($LASTEXITCODE -ne 0) { throw "External C compilation failed: $LASTEXITCODE" }

& $Clang --target=x86_64-unknown-none-elf -fno-pic `
    -c (Join-Path $sourceKernel "limine_entry.S") -o $entryObject
if ($LASTEXITCODE -ne 0) { throw "Limine startup assembly failed: $LASTEXITCODE" }

& $Compiler link $compilerObject $externalObject $entryObject `
    --target x86_64-freestanding --entry _start --linker $Linker `
    --linker-script (Join-Path $sourceKernel "kernel.ld") `
    --linker-arg --build-id=none -o $kernel
if ($LASTEXITCODE -ne 0) { throw "Freestanding kernel linking failed: $LASTEXITCODE" }

Copy-Item $kernel (Join-Path $isoRoot "kernel.elf") -Force
Copy-Item (Join-Path $sourceKernel "limine.conf") (Join-Path $isoRoot "limine.conf") -Force
foreach ($asset in @("limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin")) {
    Copy-Item (Join-Path $limineBinaryRoot $asset) (Join-Path $isoRoot $asset) -Force
}
Copy-Item (Join-Path $limineBinaryRoot "BOOTX64.EFI") `
    (Join-Path $isoRoot "EFI\BOOT\BOOTX64.EFI") -Force

$isoUnix = & $cygpath -u $iso
if ($LASTEXITCODE -ne 0) { throw "Could not convert ISO output path" }
$isoRootUnix = & $cygpath -u $isoRoot
if ($LASTEXITCODE -ne 0) { throw "Could not convert ISO source path" }

if (Test-Path $iso -PathType Leaf) {
    Remove-Item -LiteralPath $iso
}
& $Xorriso -as mkisofs `
    -b limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table `
    --efi-boot limine-uefi-cd.bin -efi-boot-part --efi-boot-image `
    -o $isoUnix $isoRootUnix
if ($LASTEXITCODE -ne 0) { throw "Kernel test ISO creation failed: $LASTEXITCODE" }

& $Limine bios-install $iso
if ($LASTEXITCODE -ne 0) { throw "Limine BIOS installation failed: $LASTEXITCODE" }

& (Join-Path $sourceKernel "run-qemu.ps1") `
    -Qemu $Qemu -Iso $iso -Uefi $Uefi `
    -SerialLog (Join-Path $WorkDir "serial.log") `
    -DebugconLog (Join-Path $WorkDir "debugcon.log") `
    -QemuLog (Join-Path $WorkDir "qemu.log")
if ($LASTEXITCODE -ne 0) { throw "QEMU boot verification failed: $LASTEXITCODE" }
