#!/bin/bash
# Compila BeatShuffler para macOS (binario universal: Apple Silicon + Intel, macOS 11 o posterior), pasa las pruebas
# y crea el instalador dist/BeatShuffler-<versión>-macOS.pkg con el VST3, el AU, el CLAP y el manual.
#
# Uso, en Terminal, dentro de la carpeta del proyecto:
#     chmod +x build_mac.sh
#     ./build_mac.sh
#
# Necesita las herramientas de línea de comandos de Xcode (xcode-select --install) y CMake 3.22 o posterior
# (https://cmake.org/download o `brew install cmake`). Tarda unos minutos la primera vez.

set -euo pipefail
cd "$(dirname "$0")"

VERSION=$(sed -n 's/^project(BeatShuffler VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
BUILD=build_mac
ART="$BUILD/BeatShuffler_artefacts/Release"
STAGE="$BUILD/pkg"
OUT="dist/BeatShuffler-$VERSION-macOS.pkg"

say() { printf '\n== %s\n' "$1"; }
fail() { printf '\nERROR: %s\n' "$1" >&2; exit 1; }

# --- Herramientas -------------------------------------------------------------------------------------------
say "Comprobando herramientas"
xcrun --find clang >/dev/null 2>&1 || fail "faltan las herramientas de Xcode. Ejecuta: xcode-select --install"
command -v cmake >/dev/null 2>&1 || fail "falta CMake. Instálalo desde https://cmake.org/download o con: brew install cmake"
command -v pkgbuild >/dev/null && command -v productbuild >/dev/null || fail "faltan pkgbuild/productbuild (vienen con macOS)"
[ -f external/JUCE/CMakeLists.txt ] || fail "falta external/JUCE (JUCE 9.0.7, etiqueta 9.0.7)"
[ "$(ls docs/manual/*.pdf | wc -l)" -eq 2 ] || fail "faltan los PDF de docs/manual"
echo "macOS $(sw_vers -productVersion), $(uname -m), $(cmake --version | head -1), versión de BeatShuffler $VERSION"

# --- Compilar -----------------------------------------------------------------------------------------------
say "Compilando (Release, universal arm64 + x86_64)"
JOBS=$(sysctl -n hw.ncpu)
cmake -S . -B "$BUILD" -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
cmake --build "$BUILD" --config Release -j "$JOBS" \
      --target BeatShuffler_VST3 BeatShuffler_AU BeatShuffler_CLAP BeatShuffler_Standalone BeatShufflerTests BeatShufflerUICheck

VST3="$ART/VST3/BeatShuffler.vst3"
AU="$ART/AU/BeatShuffler.component"
CLAP="$ART/CLAP/BeatShuffler.clap"
APP="$ART/Standalone/BeatShuffler.app"
for bundle in "$VST3" "$AU" "$CLAP" "$APP"; do
    [ -d "$bundle" ] || fail "no se ha generado $bundle"
done

say "Comprobando que los binarios son universales"
for binary in "$VST3/Contents/MacOS/BeatShuffler" "$AU/Contents/MacOS/BeatShuffler" "$CLAP/Contents/MacOS/BeatShuffler" "$APP/Contents/MacOS/BeatShuffler"; do
    archs=$(lipo -archs "$binary")
    echo "$(basename "$(dirname "$(dirname "$(dirname "$binary")")")"): $archs"
    [[ "$archs" == *arm64* && "$archs" == *x86_64* ]] || fail "$binary no es universal ($archs)"
done

# --- Pruebas ------------------------------------------------------------------------------------------------
say "Pruebas"
mkdir -p "$BUILD/resultados"
FAILED_TESTS=""
run_test() {
    local name=$1; shift
    if "$@" > "$BUILD/resultados/$name.txt" 2>&1; then
        echo "$name: $(tail -n 1 "$BUILD/resultados/$name.txt")"
    else
        echo "$name: FALLA"
        grep -F "FALLO" "$BUILD/resultados/$name.txt" || tail -n 30 "$BUILD/resultados/$name.txt"
        FAILED_TESTS="$FAILED_TESTS $name"
    fi
}
find_exe() { find "$BUILD" -type f -perm -u+x -name "$1" -not -path "*/CMakeFiles/*" | head -n 1; }
run_test motor "$(find_exe BeatShufflerTests)"
run_test interfaz "$(find_exe BeatShufflerUICheck)" "$PWD/$BUILD/capturas" vista
[ -z "$FAILED_TESTS" ] || fail "han fallado pruebas:$FAILED_TESTS (detalle en $BUILD/resultados)"

# --- Firma ad hoc -------------------------------------------------------------------------------------------
# Sin certificado de Apple Developer: firma ad hoc, la mínima para que los Mac con Apple Silicon carguen el plugin.
say "Firma ad hoc"
for bundle in "$VST3" "$AU" "$CLAP" "$APP"; do
    codesign --force --deep --sign - "$bundle"
    codesign --verify --deep --strict "$bundle" || fail "la firma de $bundle no es válida"
done

# --- auval: el validador de Apple para Audio Units -----------------------------------------------------------
# Solo encuentra el AU instalado: se copia un momento a ~/Library/Audio/Plug-Ins/Components y se quita después
# (si ya había un BeatShuffler ahí, se guarda y se devuelve).
say "auval (validador de Audio Units de Apple)"
USER_AU="$HOME/Library/Audio/Plug-Ins/Components/BeatShuffler.component"
mkdir -p "$(dirname "$USER_AU")"
BACKUP=""
if [ -e "$USER_AU" ]; then BACKUP="$BUILD/BeatShuffler.component.antes"; rm -rf "$BACKUP"; mv "$USER_AU" "$BACKUP"; fi
ditto "$AU" "$USER_AU"
killall -9 AudioComponentRegistrar 2>/dev/null || true
sleep 2
if auval -v aufx Bsh1 Btsf > "$BUILD/resultados/auval.txt" 2>&1; then AUVAL="pasa"; else AUVAL="FALLA"; fi
rm -rf "$USER_AU"
[ -n "$BACKUP" ] && mv "$BACKUP" "$USER_AU"
killall -9 AudioComponentRegistrar 2>/dev/null || true
echo "auval: $AUVAL ($(grep -E "AU VALIDATION (SUCCEEDED|FAILED)" "$BUILD/resultados/auval.txt" | head -n 1))"
[ "$AUVAL" = "pasa" ] || { tail -n 30 "$BUILD/resultados/auval.txt"; fail "auval no da por bueno el AU (ver $BUILD/resultados/auval.txt)"; }

# --- Paquete ------------------------------------------------------------------------------------------------
# Mismo criterio que en Windows: VST3 y CLAP en la subcarpeta Blackpanda. El AU va suelto en Components porque
# macOS no busca Audio Units dentro de subcarpetas.
say "Creando el instalador"
rm -rf "$STAGE"
mkdir -p "$STAGE/vst3/Library/Audio/Plug-Ins/VST3/Blackpanda" \
         "$STAGE/au/Library/Audio/Plug-Ins/Components" \
         "$STAGE/clap/Library/Audio/Plug-Ins/CLAP/Blackpanda" \
         "$STAGE/docs/Applications/Blackpanda/BeatShuffler" \
         "$STAGE/scripts" "$STAGE/components"
ditto "$VST3" "$STAGE/vst3/Library/Audio/Plug-Ins/VST3/Blackpanda/BeatShuffler.vst3"
ditto "$AU" "$STAGE/au/Library/Audio/Plug-Ins/Components/BeatShuffler.component"
ditto "$CLAP" "$STAGE/clap/Library/Audio/Plug-Ins/CLAP/Blackpanda/BeatShuffler.clap"
mkdir -p "$STAGE/app/Applications/Blackpanda/BeatShuffler"; ditto "$APP" "$STAGE/app/Applications/Blackpanda/BeatShuffler/BeatShuffler.app"
mkdir -p "$STAGE/docs/Applications/Blackpanda/BeatShuffler/Manual"; cp docs/manual/*.pdf LICENCIAS_TERCEROS.md "$STAGE/docs/Applications/Blackpanda/BeatShuffler/Manual/"

cat > "$STAGE/docs/Applications/Blackpanda/BeatShuffler/Desinstalar BeatShuffler.command" <<'EOF'
#!/bin/bash
# Quita BeatShuffler de este Mac. Tus proyectos no se tocan.
echo "Se van a borrar el VST3, el AU, el CLAP, el programa y el manual de BeatShuffler. Pedirá tu contraseña de administrador."
sudo rm -rf "/Library/Audio/Plug-Ins/VST3/Blackpanda/BeatShuffler.vst3" \
            "/Library/Audio/Plug-Ins/Components/BeatShuffler.component" \
            "/Library/Audio/Plug-Ins/CLAP/Blackpanda/BeatShuffler.clap" \
            "/Applications/Blackpanda/BeatShuffler"
sudo rmdir "/Library/Audio/Plug-Ins/VST3/Blackpanda" "/Library/Audio/Plug-Ins/CLAP/Blackpanda" "/Applications/Blackpanda" 2>/dev/null
for id in com.blackpanda.beatshuffler.vst3 com.blackpanda.beatshuffler.au com.blackpanda.beatshuffler.clap com.blackpanda.beatshuffler.app com.blackpanda.beatshuffler.docs; do
    sudo pkgutil --forget "$id" >/dev/null 2>&1
done
killall -9 AudioComponentRegistrar 2>/dev/null
echo "BeatShuffler desinstalado."
EOF
chmod +x "$STAGE/docs/Applications/Blackpanda/BeatShuffler/Desinstalar BeatShuffler.command"

# MASTER LINK: con las guías y, al terminar, en la User Library de Live de quien instala.
L=tools/instalador/master_link; A="$STAGE/docs/Applications/Blackpanda/BeatShuffler"
mkdir -p "$A/MASTER LINK" "$STAGE/scripts_docs"
cp "$L/MASTER LINK.amxd" "$L/LEEME.txt" "$A/MASTER LINK/"
touch -t "$(tr -d ' :\r\n-' < "$L/fecha.txt" | cut -c1-12)" "$A/MASTER LINK/MASTER LINK.amxd"   # su fecha: no sustituye a uno más nuevo
tr -d '\r' < "$L/postinstall_mac.sh" > "$STAGE/scripts_docs/master_link"
printf '#!/bin/sh\n"$(dirname "$0")/master_link" "/Applications/Blackpanda/BeatShuffler/MASTER LINK/MASTER LINK.amxd"\nexit 0\n' > "$STAGE/scripts_docs/postinstall"
chmod +x "$STAGE/scripts_docs/master_link" "$STAGE/scripts_docs/postinstall"

# Antes de instalar: se borra la versión anterior entera (un .pkg solo añade archivos, no quita los que sobran)
# y cualquier copia suelta en la raíz de VST3 o CLAP, para que el DAW no vea el plugin dos veces.
cat > "$STAGE/scripts/preinstall" <<'EOF'
#!/bin/bash
rm -rf "/Library/Audio/Plug-Ins/VST3/Blackpanda/BeatShuffler.vst3" "/Library/Audio/Plug-Ins/VST3/BeatShuffler.vst3" \
       "/Library/Audio/Plug-Ins/Components/BeatShuffler.component" \
       "/Library/Audio/Plug-Ins/CLAP/Blackpanda/BeatShuffler.clap" "/Library/Audio/Plug-Ins/CLAP/BeatShuffler.clap"
exit 0
EOF
# Después: que macOS vuelva a leer la lista de Audio Units (Logic y GarageBand ven el AU sin reiniciar).
cat > "$STAGE/scripts/postinstall" <<'EOF'
#!/bin/bash
killall -9 AudioComponentRegistrar 2>/dev/null
exit 0
EOF
chmod +x "$STAGE/scripts/preinstall" "$STAGE/scripts/postinstall"

# pkgbuild marca los bundles como "reubicables": si encuentra otro con el mismo identificador en otra parte del
# disco (por ejemplo, la copia compilada en esta carpeta), instala ALLÍ. Se desactiva para cada componente.
make_component() {
    local name=$1 identifier=$2 scripts=${3:-}
    local plist="$STAGE/components/$name.plist"
    pkgbuild --analyze --root "$STAGE/$name" "$plist" >/dev/null
    local i=0
    while /usr/libexec/PlistBuddy -c "Print :$i" "$plist" >/dev/null 2>&1; do
        /usr/libexec/PlistBuddy -c "Set :$i:BundleIsRelocatable false" "$plist" 2>/dev/null \
            || /usr/libexec/PlistBuddy -c "Add :$i:BundleIsRelocatable bool false" "$plist"
        i=$((i + 1))
    done
    if [ -n "$scripts" ]; then
        pkgbuild --root "$STAGE/$name" --component-plist "$plist" --identifier "$identifier" --version "$VERSION" \
                 --install-location / --scripts "$scripts" "$STAGE/components/$name.pkg" >/dev/null
    else
        pkgbuild --root "$STAGE/$name" --component-plist "$plist" --identifier "$identifier" --version "$VERSION" \
                 --install-location / "$STAGE/components/$name.pkg" >/dev/null
    fi
}
make_component vst3 com.blackpanda.beatshuffler.vst3 "$STAGE/scripts"
make_component au com.blackpanda.beatshuffler.au
make_component clap com.blackpanda.beatshuffler.clap
make_component app com.blackpanda.beatshuffler.app
make_component docs com.blackpanda.beatshuffler.docs "$STAGE/scripts_docs"

mkdir -p "$STAGE/resources"
cat > "$STAGE/resources/bienvenida.html" <<EOF
<html><body style="font-family:-apple-system,Helvetica;font-size:13px">
<h2>BeatShuffler $VERSION · Blackpanda</h2>
<p>Graba tu loop de batería, separa cada golpe y lo reordena. Se instala:</p>
<ul>
<li><b>VST3</b> en /Library/Audio/Plug-Ins/VST3/Blackpanda</li>
<li><b>Audio Unit</b> en /Library/Audio/Plug-Ins/Components (Logic, GarageBand y Ableton con AU)</li>
<li><b>CLAP</b> en /Library/Audio/Plug-Ins/CLAP/Blackpanda</li>
<li>El <b>programa BeatShuffler</b>, para usarlo sin DAW, el <b>manual</b> y el desinstalador en /Applications/Blackpanda/BeatShuffler</li>
<li><b>MASTER LINK</b>, el dispositivo de Max for Live, en tu User Library: búscalo en el navegador de Live</li>
</ul>
<p>Cierra tu DAW antes de continuar. En «Personalizar» puedes elegir qué formatos instalar.</p>
<p>Tus proyectos no se tocan.</p>
</body></html>
EOF

cat > "$STAGE/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>BeatShuffler $VERSION</title>
    <welcome file="bienvenida.html"/>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <os-version min="11.0"/>
    <choices-outline>
        <line choice="vst3"/>
        <line choice="au"/>
        <line choice="clap"/>
        <line choice="app"/>
        <line choice="docs"/>
    </choices-outline>
    <choice id="vst3" title="VST3" description="Para Ableton Live, Cubase, Studio One, Reaper, FL Studio…">
        <pkg-ref id="com.blackpanda.beatshuffler.vst3"/>
    </choice>
    <choice id="au" title="Audio Unit (AU)" description="Para Logic Pro, GarageBand y Ableton Live (si usas AU).">
        <pkg-ref id="com.blackpanda.beatshuffler.au"/>
    </choice>
    <choice id="clap" title="CLAP" description="Para Bitwig, Reaper y otros DAW con CLAP.">
        <pkg-ref id="com.blackpanda.beatshuffler.clap"/>
    </choice>
    <choice id="app" title="Programa BeatShuffler" description="Para usarlo sin DAW. En /Applications/Blackpanda/BeatShuffler.">
        <pkg-ref id="com.blackpanda.beatshuffler.app"/>
    </choice>
    <choice id="docs" title="Manual, MASTER LINK y desinstalador" description="MASTER LINK comunica Ableton Live con BeatShuffler. En /Applications/Blackpanda/BeatShuffler.">
        <pkg-ref id="com.blackpanda.beatshuffler.docs"/>
    </choice>
    <pkg-ref id="com.blackpanda.beatshuffler.vst3" version="$VERSION">vst3.pkg</pkg-ref>
    <pkg-ref id="com.blackpanda.beatshuffler.au" version="$VERSION">au.pkg</pkg-ref>
    <pkg-ref id="com.blackpanda.beatshuffler.clap" version="$VERSION">clap.pkg</pkg-ref>
    <pkg-ref id="com.blackpanda.beatshuffler.app" version="$VERSION">app.pkg</pkg-ref>
    <pkg-ref id="com.blackpanda.beatshuffler.docs" version="$VERSION">docs.pkg</pkg-ref>
</installer-gui-script>
EOF

mkdir -p dist
productbuild --distribution "$STAGE/distribution.xml" --package-path "$STAGE/components" \
             --resources "$STAGE/resources" "$OUT" >/dev/null

say "Contenido del instalador"
pkgutil --payload-files "$OUT" | grep -E "\.(vst3|component|clap|app|pdf|command|amxd)$" || fail "el instalador no contiene lo esperado"

# --- Imagen de disco (.dmg) con el instalador, el LÉEME y el manual --------------------------------------------
say "Creando la imagen de disco"
DMG="dist/BeatShuffler-$VERSION-macOS.dmg"
DMGDIR="$BUILD/dmg"
rm -rf "$DMGDIR" "$DMG"
mkdir -p "$DMGDIR"
cp "$OUT" "$DMGDIR/Instalar BeatShuffler.pkg"
sed "s/@VERSION@/$VERSION/" Tools/mac/LEEME.txt > "$DMGDIR/LÉEME.txt"
cp docs/manual/*.pdf LICENCIAS_TERCEROS.md "$DMGDIR/"
hdiutil create -volname "BeatShuffler $VERSION" -srcfolder "$DMGDIR" -fs HFS+ -format UDZO -ov "$DMG" >/dev/null
hdiutil verify "$DMG" >/dev/null 2>&1 || fail "la imagen de disco no pasa hdiutil verify"
# Se monta una vez para ver que dentro está todo y que el .pkg es idéntico al original.
MNT=$(mktemp -d)
hdiutil attach -nobrowse -readonly -mountpoint "$MNT" "$DMG" >/dev/null
ls -la "$MNT"
cmp -s "$OUT" "$MNT/Instalar BeatShuffler.pkg" && PKG_SAME=1 || PKG_SAME=0
hdiutil detach "$MNT" >/dev/null
[ "$PKG_SAME" = 1 ] || fail "el .pkg dentro del .dmg no es igual al original"

say "Listo"
echo "Instalador: $OUT ($(du -h "$OUT" | cut -f1))"
echo "Imagen de disco: $DMG ($(du -h "$DMG" | cut -f1))"
echo "No está firmado ni notarizado: la primera vez, clic derecho sobre el .pkg > Abrir > Abrir."
echo "Capturas de la interfaz en este Mac: $BUILD/capturas"
