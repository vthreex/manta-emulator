param([Parameter(Mandatory=$true)][string]$DependencyRoot)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$manifest = Get-Content (Join-Path $projectRoot 'third_party/source-manifest.json') -Raw | ConvertFrom-Json
$archive = Join-Path $projectRoot ('third_party/' + $manifest.engine_source_archive)
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant() -ne $manifest.engine_source_sha256) { throw 'Engine source checksum mismatch' }
$sourceParent = Join-Path $DependencyRoot 'engine-source'
$engineBuild = Join-Path $DependencyRoot 'engine-build'
$enginePrefix = Join-Path $DependencyRoot 'engine'
$builtHeader = Join-Path $enginePrefix 'include/unicorn/mips.h'
if ((Test-Path -LiteralPath (Join-Path $enginePrefix 'lib/libunicorn.dll.a')) -and (Test-Path -LiteralPath $builtHeader) -and (Select-String -LiteralPath $builtHeader -Pattern 'UC_MIPS_MANTA_IRQ_API' -Quiet)) { Write-Output $enginePrefix; return }   # already built with the Manta extensions (e.g. restored from the CI cache); delete the folder to rebuild
# An engine without the interrupt-line extension (built before it was applied here) is rebuilt: the native engine's cold boot needs it.
foreach ($stale in @($sourceParent, $engineBuild, $enginePrefix)) { if (Test-Path -LiteralPath $stale) { Remove-Item -Recurse -Force -LiteralPath $stale } }
# This archive is checksum verified and provided alongside the modified binary.
python -m zipfile -e $archive $sourceParent
if ($LASTEXITCODE -ne 0) { throw 'Engine extraction failed' }
$sourceRoot = Join-Path $sourceParent 'unicorn-2.1.4-manta'
# The archive carries the CP0 timer extension; add the external interrupt lines (UC_MIPS_REG_CP0_IRQ) and the TB temp bound, as
# third_party/unicorn-manta-irq.patch / tools/linux-build.sh do. Without them a cold boot stops with "MIPS external interrupt lines require
# the Manta IRQ extension of the engine".
python (Join-Path $projectRoot 'tools/patch_unicorn_irq.py') $sourceRoot
if ($LASTEXITCODE -ne 0) { throw 'Engine IRQ patch failed' }
python (Join-Path $projectRoot 'tools/patch_unicorn_temps.py') $sourceRoot
if ($LASTEXITCODE -ne 0) { throw 'Engine TB temp patch failed' }
$cmakePath = Join-Path $DependencyRoot 'cmake/data/bin/cmake.exe'
$ninjaPath = Join-Path $DependencyRoot 'bin/ninja.exe'
$compilerC = (Get-Command gcc).Source
$compilerCxx = (Get-Command g++).Source
$previousPkgConfig = $env:PKG_CONFIG
try {
 $env:PKG_CONFIG = 'false' # Use the engine's bundled GLib compatibility library.
 & $cmakePath -S $sourceRoot -B $engineBuild -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninjaPath" "-DCMAKE_C_COMPILER=$compilerC" "-DCMAKE_CXX_COMPILER=$compilerCxx" -DUNICORN_ARCH=mips -DUNICORN_BUILD_TESTS=OFF -DUNICORN_BUILD_SAMPLES=OFF -DCMAKE_BUILD_TYPE=Release
 if ($LASTEXITCODE -ne 0) { throw 'Engine configuration failed' }
 # The shared target avoids an upstream Windows static-archive symlink step.
 & $cmakePath --build $engineBuild --target unicorn --parallel
 if ($LASTEXITCODE -ne 0) { throw 'Engine compilation failed' }
} finally { $env:PKG_CONFIG = $previousPkgConfig }
New-Item -ItemType Directory -Force (Join-Path $enginePrefix 'lib') | Out-Null
Copy-Item -Recurse -Force (Join-Path $sourceRoot 'include') $enginePrefix
Copy-Item (Join-Path $engineBuild 'libunicorn.dll') (Join-Path $enginePrefix 'lib/libunicorn.dll') -Force
Copy-Item (Join-Path $engineBuild 'libunicorn.dll.a') (Join-Path $enginePrefix 'lib/libunicorn.dll.a') -Force
foreach ($dllName in @('libwinpthread-1.dll', 'libgcc_s_seh-1.dll')) {
 $dllPath = (& $compilerCxx "-print-file-name=$dllName").Trim()
 if (!(Test-Path -LiteralPath $dllPath)) { $dllPath = Join-Path (Split-Path -Parent $compilerCxx) $dllName }   # MSYS2 toolchains keep runtime DLLs next to g++
 if (!(Test-Path -LiteralPath $dllPath)) { throw "Missing compiler runtime: $dllName" }
 Copy-Item -LiteralPath $dllPath -Destination (Join-Path $enginePrefix 'lib') -Force
}
Write-Output $enginePrefix
