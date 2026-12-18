#!/bin/sh
# run_ladder.sh — the GPU test ladder in one command (plan A7.10).
#
#   run_ladder.sh [-d BIN_DIR] [-o RESULT.json]
#
# Runs T1..T7 (t1_instance .. t7_blur in BIN_DIR, default: beside this script
# or bazel-bin/tests/gpu/ladder), collects each test's one-line JSON result
# and writes {"pass": ..., "tests": [...]} to RESULT.json (default
# ladder-result.json). A test that dies without a result line is recorded as a
# failure with its exit status. POSIX sh only: it runs on the Linux oracle and
# on minikern's QuokkaOS shell alike.
#
# Exit status: 0 every test passed; 1 one failed; 77 none ran (no device).
set -u

dir=""
out="ladder-result.json"
while [ $# -gt 0 ]; do
	case "$1" in
	-d) dir="$2"; shift 2 ;;
	-o) out="$2"; shift 2 ;;
	*) echo "usage: $0 [-d BIN_DIR] [-o RESULT.json]" >&2; exit 2 ;;
	esac
done
if [ -z "$dir" ]; then
	here=$(dirname "$0")
	for d in "$here/ladder" "$here" "bazel-bin/tests/gpu/ladder"; do
		[ -x "$d/t1_instance" ] && dir="$d" && break
	done
fi
[ -n "$dir" ] && [ -x "$dir/t1_instance" ] || { echo "run_ladder: no t1_instance in ${dir:-any known place}" >&2; exit 2; }

failed=0
passed=0
skipped=0
lines=""
for t in t1_instance t2_buffer t3_transfer t4_compute t5_triangle t6_texture t7_blur; do
	# Captured whole first: in a pipeline, $? would be tail's status, not the
	# test's (POSIX sh has no pipefail).
	output=$("$dir/$t" 2>/dev/null)
	rc=$?
	line=$(printf '%s\n' "$output" | tail -n 1)
	case "$line" in
	"{"*) ;;
	*) line="{\"test\":\"$t\",\"pass\":false,\"skipped\":false,\"checksum\":\"0000000000000000\",\"ms\":0,\"device\":\"\",\"detail\":\"no result line (exit $rc)\"}" ;;
	esac
	case "$line" in
	*'"pass":true'*) passed=$((passed + 1)) ;;
	*'"skipped":true'*) skipped=$((skipped + 1)) ;;
	*) failed=$((failed + 1)) ;;
	esac
	echo "$line"
	lines="$lines${lines:+,
}  $line"
done
verdict=false
[ "$failed" -eq 0 ] && [ "$passed" -gt 0 ] && verdict=true
printf '{"pass": %s, "passed": %d, "failed": %d, "skipped": %d, "tests": [\n%s\n]}\n' \
	"$verdict" "$passed" "$failed" "$skipped" "$lines" > "$out"
echo "run_ladder: $passed passed, $failed failed, $skipped skipped -> $out"
[ "$failed" -gt 0 ] && exit 1
[ "$passed" -eq 0 ] && exit 77
exit 0
