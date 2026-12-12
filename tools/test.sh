#!/bin/sh
# Everything that tells whether Reverbatim still does what it should, in one place: CI, the VS Code tasks and /test run this.
#   tools/test.sh               the tests of the fit and the reverb, then how close the fits come (the table)
#   tools/test.sh plugin        and the plugin itself, offline (needs third_party/JUCE8)
#   tools/test.sh match         the table only
# The table is over the rooms in factory/ and tests/rooms/, and fails when a folder of them comes out above 1.25 (most). The
# folders of IRs in REVERBATIM_IRS (separated by :) get a table of their own, which fails nothing. Each IR a line with EACH=1.
# It is kept in the build folder, and the last one is shown beside it: what a change did is there at a glance.
# BUILD: the build folder (build-test). Exits non-zero when a test fails
set -eu
what=${1:-core}
case $what in core|plugin|match) ;; *) sed -n '2,9s/^# //p' "$0"; exit 2 ;; esac
most=1.25
root=$(cd "$(dirname "$0")/.." && pwd)
build=${BUILD:-$root/build-test}
cd "$root"

plugin="-DREVERBATIM_PLUGIN=OFF"
[ "$what" = plugin ] && plugin="-DREVERBATIM_PLUGIN=ON -DREVERBATIM_COPY_PLUGIN=OFF"
gen=""
command -v ninja > /dev/null && [ ! -f "$build/CMakeCache.txt" ] && gen="-G Ninja"
# shellcheck disable=SC2086
echo "== building (the first time a few minutes, $build/build.log)"
cmake -S . -B "$build" $gen -DCMAKE_BUILD_TYPE=Release $plugin > /dev/null
cmake --build "$build" --config Release --parallel --target reverbatim-tests reverbatim-tune > "$build/build.log" 2>&1 || { tail -40 "$build/build.log"; exit 1; }
bin() { find "$build" -name "$1" -type f \( -perm -u+x -o -name '*.exe' \) | head -1; }

failed=0
if [ "$what" != match ]; then
	echo "== the fit and the reverb (a minute or two; what it is at: tail -f $build/tests.log)"
	"$(bin reverbatim-tests)" > "$build/tests.log" || failed=1
	grep -E '^FAIL|passed$|FAILED$' "$build/tests.log"
fi
if [ "$what" = plugin ]; then
	echo "== the plugin (the first time it builds JUCE: several minutes, $build/build.log)"
	cmake --build "$build" --config Release --parallel --target reverbatim-plugin-test > "$build/build.log" 2>&1 || { tail -40 "$build/build.log"; exit 1; }
	t=$(bin reverbatim-plugin-test)
	# it opens a window now and then: without a display, a virtual one
	if [ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v xvfb-run > /dev/null; then t="xvfb-run -a $t"; fi
	$t > "$build/plugin-tests.log" 2>&1 || failed=1
	grep -E '^FAIL|passed$|FAILED$' "$build/plugin-tests.log"
fi

echo "== how close the fits come (1 = as close as a second recording of the room; a minute or two, more with REVERBATIM_IRS)"
each=""
[ -n "${EACH:-}" ] && each=--each
[ -f "$build/match.txt" ] && mv "$build/match.txt" "$build/match.last.txt"
"$(bin reverbatim-tune)" factory tests/rooms/* $each --most $most > "$build/match.txt" || { failed=1; mine=1; }
set --
old_ifs=$IFS
IFS=:
for d in ${REVERBATIM_IRS:-}; do [ -d "$d" ] && set -- "$@" "$d"; done
IFS=$old_ifs
if [ $# -gt 0 ]; then
	echo "== yours (REVERBATIM_IRS)" >> "$build/match.txt"
	"$(bin reverbatim-tune)" "$@" $each | grep -v '^left out' >> "$build/match.txt"
fi
if [ -f "$build/match.last.txt" ]; then
	echo "now:"
	cat "$build/match.txt"
	echo "the last time:"
	grep '^=' "$build/match.last.txt"
else
	cat "$build/match.txt"
fi
[ -n "${mine:-}" ] && echo "FAILED: a room in factory/ or tests/rooms/ fits less closely than $most, or not at all (FAIL above)"
[ $failed = 0 ] || [ -n "${mine:-}" ] || echo "FAILED: $build/tests.log and $build/plugin-tests.log say which"
exit $failed
