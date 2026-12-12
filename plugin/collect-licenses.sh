#!/usr/bin/env bash
# Fills a folder with the licence texts that must go with every Reverbatim binary:
#   plugin/collect-licenses.sh <folder>
# Run it from anywhere, after third_party/JUCE8 has been checked out as the README describes.
set -euo pipefail

out=${1:?usage: collect-licenses.sh <folder>}
root=$(cd "$(dirname "$0")/.." && pwd)
juce=$root/third_party/JUCE8
mods=$juce/modules

mkdir -p "$out"

# name in the folder <- file in the source tree
put() { cp "$2" "$out/$1"; }

put LICENSE "$root/LICENSE"
put LICENSE-AGPL-3.0 "$root/LICENSE-AGPL-3.0"
put THIRD-PARTY-NOTICES.md "$root/THIRD-PARTY-NOTICES.md"
put Figtree-OFL.txt "$root/ui/Figtree-OFL.txt"

# where the recordings in the plugin are from, and what was changed in them (CC BY asks for both)
put spaces-README.md "$root/factory/README.md"
put samples-README.md "$root/sample/README.md"

put JUCE-LICENSE.md "$juce/LICENSE.md"
put VST3-SDK-LICENSE.txt "$mods/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt"
put HarfBuzz-COPYING.txt "$mods/juce_graphics/fonts/harfbuzz/COPYING"
put SheenBidi-LICENSE.txt "$mods/juce_graphics/unicode/sheenbidi/LICENSE"
put libpng-LICENSE.txt "$mods/juce_graphics/image_formats/pnglib/LICENSE"
put IJG-JPEG-README.txt "$mods/juce_graphics/image_formats/jpglib/README"
put zlib-README.txt "$mods/juce_core/zip/zlib/README"
put FLAC-LICENSE.txt "$mods/juce_audio_formats/codecs/flac/Flac Licence.txt"
put OggVorbis-LICENSE.txt "$mods/juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt"

# the change made to JUCE: part of the source that goes with a binary
put juce8-linux-webview.patch "$root/plugin/patches/juce8-linux-webview.patch"

# macOS builds have the Audio Unit, which is built on Apple's Audio Unit SDK
if [ "$(uname)" = "Darwin" ]; then
	put AudioUnitSDK-LICENSE.txt "$mods/juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt"
fi

# Windows builds link Microsoft's WebView2 loader; its licence is in the NuGet package
if [ -n "${USERPROFILE:-}" ]; then
	found=
	for f in "$USERPROFILE"/AppData/Local/PackageManagement/NuGet/Packages/*Microsoft.Web.WebView2*/LICENSE.txt; do
		if [ -f "$f" ]; then
			cp "$f" "$out/WebView2-LICENSE.txt"
			found=1
			break
		fi
	done
	if [ -z "$found" ]; then
		echo "::warning::WebView2 LICENSE.txt was not found in the NuGet package folder: add it to $out by hand"
	fi
fi

echo "licences collected in $out"
