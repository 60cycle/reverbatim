#!/usr/bin/env bash
# Fails when an audio file is tracked that the README beside it does not name: every recording that goes out
# with Reverbatim has its source and licence there (factory/README.md, sample/README.md).
set -euo pipefail
cd "$(dirname "$0")/.."

bad=0
while IFS= read -r f; do
	name=$(basename "$f")
	readme=$(dirname "$f")/README.md
	if ! grep -q -F -e "\`$name\`" -e "\`${name%.*}\`" "$readme" 2>/dev/null; then
		echo "::error::$f is not named in $readme, with its source and licence" >&2
		bad=1
	fi
done < <(git ls-files | grep -i -E '\.(wav|aiff?|flac|ogg|mp3|opus|m4a)$' || true)
exit $bad
