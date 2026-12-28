# Crea dist\Instalar BeatShuffler <version>.exe con el VST3 y el CLAP compilados y los PDF de docs\manual.
#   powershell -ExecutionPolicy Bypass -File empaquetar.ps1 [-Compilado <carpeta>]
param([string] $Compilado = (Join-Path $PSScriptRoot 'build'))
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$version = [regex]::Match((Get-Content (Join-Path $root 'CMakeLists.txt') -Raw), 'project\(BeatShuffler VERSION ([\d.]+)').Groups[1].Value
$iscc = @((Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 7\ISCC.exe'), (Join-Path $env:ProgramFiles 'Inno Setup 7\ISCC.exe')) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'No encuentro Inno Setup 7 (ISCC.exe): https://jrsoftware.org/isdl.php' }
$art = Join-Path $Compilado 'BeatShuffler_artefacts\Release'
$stage = Join-Path $env:TEMP ('BeatShufflerInno_' + [guid]::NewGuid().ToString('N'))
$out = Join-Path $root 'dist'

# Sin sus recursos el plugin abre, pero se queda sin HQ, sin segundo oido o sin kits: mejor no empaquetar.
$needed = 'htdemucs_drums.bsnn', 'roformer_drums.bsnn', 'adtof_drums.bsnn', 'references.bsref', 'tom_samples.flac', 'perc_acoustic.flac', 'perc_machine.flac', 'BeatShuffler-Guia-rapida.pdf', 'BeatShuffler-Guia-completa.pdf'
foreach ($dir in "$art\VST3\BeatShuffler.vst3\Contents\Resources", "$art\CLAP\BeatShuffler.resources") {
    foreach ($file in $needed) { if (-not (Test-Path "$dir\$file")) { throw "Falta $file en $dir. Compila antes BeatShuffler_VST3 y BeatShuffler_CLAP." } }
}
$bin = "$art\VST3\BeatShuffler.vst3\Contents\x86_64-win\BeatShuffler.vst3"
if ((Get-Item $bin).VersionInfo.FileVersion -notlike "$version*") { throw "El VST3 compilado no es la version $version." }

New-Item -ItemType Directory -Force $out, "$stage\VST3", "$stage\CLAP", "$stage\Manual", "$stage\MASTER LINK" | Out-Null
try {
    Copy-Item "$art\VST3\BeatShuffler.vst3" "$stage\VST3" -Recurse
    Copy-Item "$art\CLAP\BeatShuffler.clap" "$stage\CLAP"
    Copy-Item "$art\CLAP\BeatShuffler.resources" "$stage\CLAP" -Recurse
    # Los manuales de ahora, tambien dentro del plugin (al compilar solo se copian cuando se enlaza)
    foreach ($dir in 'Manual', 'VST3\BeatShuffler.vst3\Contents\Resources', 'CLAP\BeatShuffler.resources') { Copy-Item "$root\docs\manual\*.pdf" "$stage\$dir" -Force }
    # MASTER LINK, con su fecha: la copia de la User Library solo se cambia por una mas nueva
    $link = "$root\tools\instalador\master_link"
    Copy-Item "$link\MASTER LINK.amxd", "$link\LEEME.txt" "$stage\MASTER LINK"
    (Get-Item "$stage\MASTER LINK\MASTER LINK.amxd").LastWriteTime = [datetime]::ParseExact((Get-Content "$link\fecha.txt" -Raw).Trim(), 'yyyy-MM-dd HH:mm:ss', [Globalization.CultureInfo]::InvariantCulture)
    [IO.File]::WriteAllText("$stage\licencia.txt", (Get-Content "$root\LICENCIAS_TERCEROS.md" -Raw -Encoding UTF8), (New-Object Text.UTF8Encoding $true))
    & $iscc /Q "/DVersion=$version" "/DOrigen=$stage" "/DSalida=$out" "$root\tools\instalador\windows\beatshuffler.iss"
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup fallo ($LASTEXITCODE)" }
}
finally { Remove-Item $stage -Recurse -Force }
Get-Item "$out\Instalar BeatShuffler $version.exe" | Select-Object FullName, Length
