# Copia BeatShuffler.vst3 a la carpeta estandar de plugins VST3 de Windows.
# Ejecutar en PowerShell como administrador:  .\install.ps1

$ErrorActionPreference = "Stop"

# Junto al script (paquete descomprimido) o en la carpeta de compilacion del proyecto.
$source = Join-Path $PSScriptRoot "BeatShuffler.vst3"
if (-not (Test-Path $source)) {
    $source = Join-Path $PSScriptRoot "build\BeatShuffler_artefacts\Release\VST3\BeatShuffler.vst3"
}
$targetDir = Join-Path $env:CommonProgramFiles "VST3"
$target = Join-Path $targetDir "BeatShuffler.vst3"

if (-not (Test-Path $source)) {
    Write-Host "No encuentro el plugin compilado en: $source" -ForegroundColor Red
    Write-Host "Compilalo primero con .\build.ps1"
    exit 1
}

$isAdmin = ([Security.Principal.WindowsPrincipal] [Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) {
    Write-Host "Hace falta abrir PowerShell como administrador para escribir en $targetDir" -ForegroundColor Yellow
    exit 1
}

New-Item -ItemType Directory -Force $targetDir | Out-Null
if (Test-Path $target) { Remove-Item -Recurse -Force $target }
Copy-Item -Recurse $source $target

Write-Host "Instalado en $target" -ForegroundColor Green
Write-Host "En Ableton: Preferencias > Plug-ins > activa 'Use VST3 Plug-in System Folders' y pulsa 'Rescan'."
