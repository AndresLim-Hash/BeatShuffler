# Compila BeatShuffler (VST3) y ejecuta las pruebas.  Uso: .\build.ps1

$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -property installationPath
    $cmake = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
}

if (-not (Test-Path "build\CMakeCache.txt")) {
    & $cmake -S . -B build -A x64
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& $cmake --build build --config Release --parallel --target BeatShuffler_VST3 BeatShufflerTests
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& .\build\BeatShufflerTests_artefacts\Release\BeatShufflerTests.exe
exit $LASTEXITCODE
