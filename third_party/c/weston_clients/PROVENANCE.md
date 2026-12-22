# weston's simple-shm, vendored unmodified (plan E4.8)

| | |
|---|---|
| Upstream | https://gitlab.freedesktop.org/wayland/weston, release 16.0.2 (2026-10-26) |
| Archive | `weston-16.0.2.tar.xz`, sha256 `49dd87d18cb229384264d2f69cb5a51f14f61a111e9227bfedb91b3ca8c39643`; signature good, Marius Vlad `7032 877A 3EB1 EAE3 E4DC 9DFB F634 12E6 0947 D6EF` |
| Vendored | 2026-12-22 |
| Licence | MIT (`COPYING`); the files keep their copyright lines |

Kept, byte for byte: `clients/simple-shm.c`, `shared/os-compatibility.{c,h}`, `include/libweston/zalloc.h`.
`config.h` is written by hand: what weston's meson sets for these files on Linux. Nothing else of weston.

It is E4.8's "unmodified Wayland test client": an xdg toplevel drawn from wl_shm buffers (frame callbacks pace
it), a keyboard that quits on Escape. It links RIO's port of libwayland-client unchanged; the host test
(`//userland/ui/displayd:wl_clients_test`) runs it against displayd's Wayland server, and `build_board.sh` builds it
for the board, where it connects through the kernel's ports (installed as `/usr/bin/simple-shm`, the sender the
port's policy names).
