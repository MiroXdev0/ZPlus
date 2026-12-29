param(
    [string] $Qemu = "C:\Program Files\qemu\qemu-system-x86_64.exe",
    [string] $Iso = "$PSScriptRoot\zplus-kernel.iso",
    [string] $Uefi = "C:\Program Files\qemu\share\edk2-x86_64-code.fd",
    [string] $SerialLog = "$PSScriptRoot\qemu-serial.log",
    [string] $DebugconLog = "$PSScriptRoot\qemu-debugcon.log",
    [string] $QemuLog = "$PSScriptRoot\qemu.log",
    [ValidateRange(1, 600)]
    [int] $TimeoutSeconds = 90
)

$ErrorActionPreference = "Stop"

foreach ($file in @($Qemu, $Iso, $Uefi)) {
    if (-not (Test-Path $file -PathType Leaf)) {
        throw "Required QEMU boot file not found: $file"
    }
}

foreach ($log in @($SerialLog, $DebugconLog, $QemuLog)) {
    Set-Content -Path $log -Value "" -NoNewline
}

$qemuArguments = @(
    "-accel", "tcg",
    "-drive", "if=pflash,format=raw,readonly=on,file=$Uefi",
    "-cdrom", $Iso,
    "-m", "256M",
    "-vga", "none",
    "-display", "none",
    "-serial", "stdio",
    "-debugcon", "file:$DebugconLog",
    "-global", "isa-debugcon.iobase=0xe9",
    "-monitor", "none",
    "-no-reboot",
    "-no-shutdown"
)
$quotedArguments = $qemuArguments | ForEach-Object {
    '"' + $_.Replace('"', '\"') + '"'
}

$process = Start-Process `
    -FilePath $Qemu `
    -ArgumentList ($quotedArguments -join " ") `
    -RedirectStandardOutput $SerialLog `
    -RedirectStandardError $QemuLog `
    -PassThru `
    -NoNewWindow

$expectedLines = @(
    "ZPlus Kernel: entry reached",
    "ZPlus Kernel: serial initialized",
    "ZPlus Kernel: boot successful"
)
$bootObserved = $false
$deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)

while ([DateTime]::UtcNow -lt $deadline) {
    $process.Refresh()
    if ($process.HasExited) { break }

    [string] $serial = Get-Content -Path $SerialLog -Raw -ErrorAction SilentlyContinue
    if ($serial -and @($expectedLines | Where-Object { $serial.Contains($_) }).Count -eq $expectedLines.Count) {
        $bootObserved = $true
        break
    }

    Start-Sleep -Milliseconds 250
}

$process.Refresh()
if (-not $process.HasExited) {
    Stop-Process -Id $process.Id -Force
    $process.WaitForExit()
}

$serial = Get-Content -Path $SerialLog -Raw -ErrorAction SilentlyContinue
$missingLines = @($expectedLines | Where-Object { -not $serial.Contains($_) })
if ($missingLines.Count -gt 0) {
    throw "QEMU did not capture expected kernel serial output. Missing: $($missingLines -join ', '). See $SerialLog and $QemuLog."
}

if (-not $bootObserved) {
    Write-Host "Kernel serial boot markers were captured before the $TimeoutSeconds-second QEMU timeout."
}
Write-Host "QEMU serial evidence: $SerialLog"
Write-Host "QEMU debugcon evidence: $DebugconLog"
