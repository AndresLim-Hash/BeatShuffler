#!/bin/bash
# Instala BeatShuffler en el Mac (VST3 y Audio Unit) para tu usuario.
# Uso: abre Terminal en esta carpeta y ejecuta:  bash install-mac.sh
set -e
cd "$(dirname "$0")"

VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
mkdir -p "$VST3_DIR" "$AU_DIR"

for plugin in BeatShuffler.vst3:"$VST3_DIR" BeatShuffler.component:"$AU_DIR"; do
    name="${plugin%%:*}"
    target="${plugin#*:}"
    if [ -d "$name" ]; then
        rm -rf "$target/$name"
        cp -R "$name" "$target/"
        # Quitar la marca de "descargado de internet" para que macOS lo deje cargar
        xattr -cr "$target/$name"
        echo "Instalado $target/$name"
    fi
done

# Que macOS vuelva a buscar Audio Units
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "Listo. En Ableton: Preferencias > Plug-ins > activa VST3 (o Audio Units) y pulsa Rescan."
