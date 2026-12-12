#!/bin/sh
# The fitter improves itself: tools/improve.sh <minutes> [folder with impulse responses]...
# Looks for better constants (tools/reverbatim-tune.cpp) over the rooms in factory/, tests/rooms/ and the folders given, with most of
# them deciding and the rest as an exam. If it finds any: writes them into fit/Tuning.inc, raises kFitterVersion, makes the fits in
# factory/ anew and runs the tests. A failed test puts everything back. It commits nothing: read the diff, listen, then commit.
# SEED=n looks in other places. Constants it leaves alone: starts (it buys closeness with time), mostMixSec (with a longer early part)
# Every run that keeps better constants is kept in HISTORY (improve-history/, not in git: it names your own IRs too). To see what
# each changed, open improve-history/index.html: the match over the runs, the constants, and each IR before and after
set -eu
[ $# -ge 1 ] || { sed -n '2,8s/^# //p' "$0"; exit 2; }
minutes=$1
shift
for d in "$@"; do [ -e "$d" ] || { echo "$d: not there"; exit 2; }; done
root=$(cd "$(dirname "$0")/.." && pwd)
build=${BUILD:-$root/build-tune}	# of its own: without the plugin, and nothing is installed
n=0
for d in "$@"; do	# as seen from here, before the cd
	case $d in /*) ;; *) d=$PWD/$d ;; esac
	set -- "$@" "$d"
	n=$((n + 1))
done
shift $n
cd "$root"
# one at a time: a second run would delete this one's logs and record, build over it and write the same constants.
# The lock goes with the last process holding it, even one killed
mkdir -p "$build"
exec 9> "$build/improve.lock"
flock -n 9 || { echo "tools/improve.sh is already running (on $build)"; exit 1; }
git diff --quiet HEAD -- fit/Tuning.inc fit/Fit.h factory || { echo "fit/Tuning.inc, fit/Fit.h or factory/ have changes: commit them first, so that these can be told apart"; exit 1; }

compile() { cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release -DREVERBATIM_PLUGIN=OFF > /dev/null && cmake --build "$build" --parallel > "$build/build.log" 2>&1 || { tail -30 "$build/build.log"; return 1; }; }
refit() { for f in factory/*.wav; do "$build/reverbatim" fit "$f" -o "${f%.wav}.json" || return 1; done; }
back() { git checkout -q HEAD -- fit/Tuning.inc fit/Fit.h factory; echo "everything is back as it was"; }

# the run into the history, one JSON line, and the page to look at it with: a run that kept nothing is not kept
history=${HISTORY:-$root/improve-history}
started=$(date -Iseconds)
commit=$(git rev-parse --short HEAD)
remember() {
	mkdir -p "$history"
	{
		printf '{"when":"%s","commit":"%s","version":%s,"outcome":"%s","irs":[' "$started" "$commit" \
			"$(sed -n 's/.*kFitterVersion = \([0-9]*\);.*/\1/p' fit/Fit.h)" "$outcome"
		first=1
		for d in factory tests/rooms/* "$@"; do
			[ $first = 1 ] || printf ','
			first=0
			printf '"%s"' "$(printf '%s' "$d" | sed 's/[\\"]/\\&/g')"
		done
		printf '],"log":'
		# the log as a JSON string, without the progress lines
		if [ -f "$build/tune.log" ]; then
			printf '"'
			tr '\t' ' ' < "$build/tune.log" | sed -e 's/\r.*//' -e 's/[\\"]/\\&/g' -e 's/$/\\n/' | tr -d '\n'
			printf '"'
		else printf 'null'; fi
		printf ',"tune":'
		if [ -s "$build/record.json" ]; then tr -d '\n' < "$build/record.json"; else printf 'null'; fi
		printf '}\n'
	} >> "$history/runs.jsonl"
	{ echo 'window.RUNS = ['; sed 's/$/,/' "$history/runs.jsonl"; echo '];'; } > "$history/history.js"
	cp "$root/tools/improve-history.html" "$history/index.html"
	echo "kept in the history: $history/index.html"
}

mkdir -p "$build"
rm -f "$build/tests.log" "$build/tune.log" "$build/record.json"
compile
trap 'back; exit 1' INT TERM
"$build/reverbatim-tune" factory tests/rooms/* "$@" --minutes "$minutes" --seed "${SEED:-$(date +%s)}" --keep starts --keep mostMixSec --write fit/Tuning.inc --record "$build/record.json" | tee "$build/tune.log"
if git diff --quiet HEAD -- fit/Tuning.inc; then echo "nothing better found"; exit 0; fi

version=$(sed -n 's/.*kFitterVersion = \([0-9]*\);.*/\1/p' fit/Fit.h)
sed "s/kFitterVersion = $version;/kFitterVersion = $((version + 1));/" fit/Fit.h > "$build/Fit.h" && cat "$build/Fit.h" > fit/Fit.h
if compile && refit && "$build/reverbatim-tests" > "$build/tests.log"
then
	echo "better, and the tests pass. To look at: git diff fit/Tuning.inc fit/Fit.h"
	outcome=better
	remember "$@"
else
	grep FAIL "$build/tests.log" 2> /dev/null || true
	back
	exit 1
fi
