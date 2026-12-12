# Builds the one-file Windows installer MantaEmulator-Setup-v<VERSION>.exe (Inno Setup 6) from an already built tree.
# Needs: build/manta.exe etc. (tools/bootstrap.ps1), Python with PySide6 + PyInstaller, Inno Setup 6 (installed via choco if missing).
#   ./tools/windows/build_installer.ps1 [-Version 1.2.1] [-OutDir dist] [-WithFirmware]
# -WithFirmware also ships the stock firmware images (<app>/firmware/), the live save state (<app>/work/checkpoints/) and
# manta_native_full.exe (the fast engine: the stock firmware recompiled into the exe, so it is firmware too). Build it first with
#   python android/tools/prepare_gen.py; ./tools/bootstrap.ps1 -Targets manta,manta_native_full,sunplus_run,core_tests
# Without it the installer carries no firmware in any form, and manta_native_full.exe is left out even if it was built.
param(
    [string]$Version = '',
    [string]$OutDir = 'dist',
    [switch]$WithFirmware
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
Set-Location $root
if (-not $Version) { $Version = (Get-Content VERSION -Raw).Trim() }
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "bad version '$Version'" }

# 1. the Qt app (PyInstaller one-folder)
python frontend/build_release.py --dist build/pyi-dist --work build/pyi-build
if ($LASTEXITCODE -ne 0) { throw 'PyInstaller failed' }

# 2. stage: app + emulator binaries + configs + licenses/source (GPL: the patched engine source ships with the binary)
$stage = Join-Path $root 'build/installer-stage'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force "$stage/bin", "$stage/licenses", "$stage/source" | Out-Null
Copy-Item -Recurse build/pyi-dist/MantaControl/* $stage
$exes = 0
$wanted = @('manta.exe', 'sunplus_run.exe')
if ($WithFirmware) {
    if (-not (Test-Path build/manta_native_full.exe)) { throw '-WithFirmware needs build/manta_native_full.exe (prepare_gen.py + bootstrap)' }
    $wanted = @('manta_native_full.exe') + $wanted
}
foreach ($exe in $wanted) { if (Test-Path "build/$exe") { Copy-Item "build/$exe" "$stage/bin/"; $exes++ } }
if ($exes -eq 0) { throw 'no emulator executables in build/ (run tools/bootstrap.ps1 first)' }
Copy-Item build/.deps/engine/lib/*.dll "$stage/bin/"
Copy-Item -Recurse configs "$stage/"
# run-time files the emulator profiles name relative to the working folder (the app runs emulators from the install folder)
New-Item -ItemType Directory -Force "$stage/work/checkpoints", "$stage/outputs/manta-emulator/configs" | Out-Null
Copy-Item site/live/files/pm-ir-fifo-replay-policy.tsv "$stage/work/"
Copy-Item -Recurse configs/diagnostics "$stage/outputs/manta-emulator/configs/"
if ($WithFirmware) {
    New-Item -ItemType Directory -Force "$stage/firmware" | Out-Null
    Copy-Item firmware/*.bin, firmware/README.md "$stage/firmware/"
    # the live page's NO SIGNAL state, under the name the app loads by default (emulator_session.default_snapshot); checked on
    # 2026-12-12 with the app's own LCD4214 arguments on the native engine: loads and shows the firmware's NO SIGNAL OSD
    Copy-Item site/live/state.snap "$stage/work/checkpoints/no-signal-ready-v2.snap"
}
Copy-Item README.md, LICENSE, VERSION "$stage/"
Copy-Item third_party/UNICORN-COPYING, third_party/UNICORN-COPYING.LGPL2, third_party/WINPTHREADS-COPYING "$stage/licenses/"
Copy-Item -Recurse third_party/gcc-runtime-licenses "$stage/licenses/"
Copy-Item third_party/libmpeg2/COPYING "$stage/licenses/LIBMPEG2-COPYING"
Copy-Item third_party/unicorn-2.1.4-manta-source.zip, third_party/source-manifest.json "$stage/source/"

# 3. Inno Setup
$iscc = (Get-Command iscc.exe -ErrorAction SilentlyContinue).Source
if (-not $iscc) {
    foreach ($p in @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe")) {
        if (Test-Path $p) { $iscc = $p; break }
    }
}
if (-not $iscc) {
    choco install innosetup -y --no-progress | Out-Host
    $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe"
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$out = (Resolve-Path $OutDir).Path
& $iscc "/DAppVersion=$Version" "/DStageDir=$stage" "/DOutDir=$out" tools/windows/manta-emulator.iss
if ($LASTEXITCODE -ne 0) { throw 'ISCC failed' }
$setup = Join-Path $out "MantaEmulator-Setup-v$Version.exe"
if (-not (Test-Path $setup)) { throw "installer not produced: $setup" }
Write-Host "built $setup"
$setup
