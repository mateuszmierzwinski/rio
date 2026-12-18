#!/bin/sh
# run_ladder_oracle.sh — the GPU test ladder on the Linux oracle (plan A7.11).
#
#   tools/linux/run_ladder_oracle.sh [board] [out.json]
#
# The ladder (tests/gpu) is built natively on the board, which runs the disk
# oracle with the GPU dtb: there is no Bazel toolchain for riscv64 glibc, and
# a musl binary cannot dlopen the oracle's glibc Vulkan loader. Bazel makes
# the SPIR-V headers here (the host's glslc), laid out as the sources include
# them; the board's gcc compiles the same sources (the harness library's
# list from harness/BUILD, not its tests, which have their own main) with the
# same flags as
# tests/gpu's BUILD files (-std=c11 -Wall -Wextra -Werror), against the
# oracle's Vulkan-Headers v1.4.341, and run_ladder.sh runs T1-T7 there.
# The JSON result is copied back to out.json (default: a dated file under
# refs/linux-oracle/ladder/).
set -eu

board=${1:-192.168.86.20}
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${2:-$root/refs/linux-oracle/ladder/$(date -u +%Y-%m-%d)-ladder.json}
known="$root/.cache/linux-oracle/known_hosts_disk"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

log() { echo "run_ladder_oracle: $*"; }

on_board() {
	ssh -o BatchMode=yes -o UserKnownHostsFile="$known" -o StrictHostKeyChecking=yes "root@$board" "$@"
}

# stage_sources lays out tests/gpu and its generated shader headers as the
# sources include them ("tests/gpu/shaders/<name>.h").
stage_sources() {
	cd "$root"
	bazel build //tests/gpu/shaders:all >/dev/null 2>&1
	mkdir -p "$stage/tests/gpu/shaders"
	cp -r tests/gpu/harness tests/gpu/ladder tests/gpu/run_ladder.sh "$stage/tests/gpu/"
	for t in double_comp triangle_vert triangle_frag quad_vert textured_frag blur_comp; do
		cp "$(bazel cquery --output=files "//tests/gpu/shaders:$t" 2>/dev/null)" "$stage/tests/gpu/shaders/"
	done
}

stage_sources
on_board 'test "$(findmnt -no LABEL /)" = LINUX && test -e /dev/dri/renderD128' ||
	{ log "$board is not the disk oracle with a GPU render node"; exit 1; }
log "building the ladder on $board"
tar -C "$stage" -cf - tests | on_board 'rm -rf /root/rio-ladder && mkdir -p /root/rio-ladder && tar -C /root/rio-ladder -xf -'
on_board 'cd /root/rio-ladder && mkdir -p bin && F="-std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -I. -Itests/gpu/harness -Itests/gpu/ladder -I/usr/local/include" &&
	H=$(for c in output result vk_compute vk_context vk_graphics vk_image vk_memory vk_result vk_texture; do printf "tests/gpu/harness/%s.c " $c; done) &&
	for t in t1_instance t2_buffer t3_transfer t4_compute t5_triangle t6_texture t7_blur; do
		gcc $F -o bin/$t tests/gpu/ladder/$t.c tests/gpu/ladder/ladder.c $H -ldl || exit 1
	done'
log "running T1-T7"
mkdir -p "$(dirname "$out")"
set +e
on_board 'cd /root/rio-ladder && PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1 sh tests/gpu/run_ladder.sh -d bin -o /root/rio-ladder/ladder.json'
rc=$?
set -e
on_board 'cat /root/rio-ladder/ladder.json' > "$out"
log "result in $out (runner exit $rc)"
exit "$rc"
