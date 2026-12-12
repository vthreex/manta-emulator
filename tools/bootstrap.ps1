param([string]$BuildDirectory = 'build', [string[]]$Targets = @())   # -Targets manta,core_tests builds only those (CI); default: everything
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$buildRoot = Join-Path $projectRoot $BuildDirectory
$dependencyRoot = Join-Path $buildRoot '.deps'
New-Item -ItemType Directory -Force -Path $dependencyRoot | Out-Null
$pipPackages = @('unicorn==2.1.4', 'capstone==5.0.6', 'cmake==4.4.4', 'ninja==1.13.2')
$cmakePath = Join-Path $dependencyRoot 'cmake/data/bin/cmake.exe'
$ninjaPath = Join-Path $dependencyRoot 'bin/ninja.exe'
$pipStamp = Join-Path $dependencyRoot 'pip-packages.txt'   # skip the reinstall when the same pinned set is already there (incremental runs, CI cache)
if (!((Test-Path -LiteralPath $pipStamp) -and (Test-Path -LiteralPath $cmakePath) -and (Test-Path -LiteralPath $ninjaPath) -and ((Get-Content -LiteralPath $pipStamp -Raw).Trim() -eq ($pipPackages -join ' ')))) {
 python -m pip install --disable-pip-version-check --upgrade --target $dependencyRoot @pipPackages
 if ($LASTEXITCODE -ne 0) { throw 'Dependency install failed' }
 Set-Content -LiteralPath $pipStamp -Value ($pipPackages -join ' ')
}
& (Join-Path $PSScriptRoot 'build_unicorn.ps1') -DependencyRoot $dependencyRoot
$unicornRoot = Join-Path $dependencyRoot 'engine'
$importLibrary = Join-Path $unicornRoot 'lib/libunicorn.dll.a'
# ccache in front of gcc/g++ when it is on PATH (CI installs it); set MANTA_NO_CCACHE=1 to build without it
$launcherArgs = @('-DCMAKE_C_COMPILER_LAUNCHER=', '-DCMAKE_CXX_COMPILER_LAUNCHER=')   # cleared, in case an earlier configure set it
$ccache = Get-Command ccache -ErrorAction SilentlyContinue
if ($ccache -and !$env:MANTA_NO_CCACHE) { $launcherArgs = @("-DCMAKE_C_COMPILER_LAUNCHER=$($ccache.Source)", "-DCMAKE_CXX_COMPILER_LAUNCHER=$($ccache.Source)"); Write-Host "using ccache: $($ccache.Source)" }
& $cmakePath -S $projectRoot -B $buildRoot -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninjaPath" @launcherArgs "-DUNICORN_ROOT=$unicornRoot" "-DUNICORN_LIBRARY=$importLibrary" "-DUNICORN_INCLUDE=$unicornRoot/include" -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
$targetArgs = @(); if ($Targets.Count) { $targetArgs = @('--target') + $Targets }
& $cmakePath --build $buildRoot @targetArgs
if ($LASTEXITCODE -ne 0) { Write-Warning 'Build step failed; retrying once (a freshly linked .exe can be locked by a virus scanner)'; & $cmakePath --build $buildRoot @targetArgs }
if ($LASTEXITCODE -ne 0) { throw 'Build failed' }
& (Join-Path $dependencyRoot 'cmake/data/bin/ctest.exe') --test-dir $buildRoot --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'Tests failed' }
