#!/bin/bash
# Builds the macOS installer, with the VST3, the Audio Unit and the app as parts to choose from.
# Usage: installer/mac/build-pkg.sh <name> <version> <artefacts folder> <output folder>
#
# To sign it, set SIGN_APP ("Developer ID Application: ...") and SIGN_INSTALLER ("Developer ID
# Installer: ..."). Without them Macs show a warning when it's opened.
set -euo pipefail

name="$1" version="$2" artefacts="$3" output="$4"
here="$(cd "$(dirname "$0")" && pwd)"
id="com.fortyvolts.anythingtodrum"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$output"

part() { # <part> <bundle> <where it goes> [scripts folder]
    local root="$work/$1-root" extra=()
    mkdir -p "$root"
    cp -R "$2" "$root/"
    if [ -n "${SIGN_APP:-}" ]; then
        codesign --force --timestamp --options runtime --sign "$SIGN_APP" "$root/$(basename "$2")"
    fi
    # Always install to the standard place, not to wherever an older copy happens to be.
    pkgbuild --analyze --root "$root" "$work/$1.plist" > /dev/null
    plutil -replace 0.BundleIsRelocatable -bool NO "$work/$1.plist"
    if [ -n "${4:-}" ]; then extra=(--scripts "$4"); fi
    pkgbuild --root "$root" --component-plist "$work/$1.plist" --identifier "$id.$1" --version "$version" \
             --install-location "$3" ${extra[@]+"${extra[@]}"} "$work/$1.pkg"
}
part vst3 "$artefacts/VST3/$name.vst3" "/Library/Audio/Plug-Ins/VST3"
part au "$artefacts/AU/$name.component" "/Library/Audio/Plug-Ins/Components" "$here/au-scripts"
part app "$artefacts/Standalone/$name.app" "/Applications"

cat > "$work/distribution.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>$name $version</title>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <volume-check><allowed-os-versions><os-version min="10.13"/></allowed-os-versions></volume-check>
    <choices-outline><line choice="vst3"/><line choice="au"/><line choice="app"/></choices-outline>
    <choice id="vst3" title="VST3 plugin" description="For Ableton Live, FL Studio, Cubase, Studio One, Reaper and others."><pkg-ref id="$id.vst3"/></choice>
    <choice id="au" title="Audio Unit" description="For Logic Pro and GarageBand."><pkg-ref id="$id.au"/></choice>
    <choice id="app" title="App" description="Works without a DAW."><pkg-ref id="$id.app"/></choice>
    <pkg-ref id="$id.vst3" version="$version">vst3.pkg</pkg-ref>
    <pkg-ref id="$id.au" version="$version">au.pkg</pkg-ref>
    <pkg-ref id="$id.app" version="$version">app.pkg</pkg-ref>
</installer-gui-script>
XML
sign=()
if [ -n "${SIGN_INSTALLER:-}" ]; then sign=(--sign "$SIGN_INSTALLER" --timestamp); fi
pkg="$output/$name-$version-macOS.pkg"
productbuild --distribution "$work/distribution.xml" --package-path "$work" ${sign[@]+"${sign[@]}"} "$pkg"
echo "Built $pkg"
