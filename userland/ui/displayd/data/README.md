# displayd's data

`us.xkb`: the keymap displayd hands every Wayland client (`wl_keyboard.keymap`, plan E4.8): the US layout on evdev
keycodes, as one resolved XKB keymap. Generated on 2026-12-21 from xkeyboard-config 2.47 (HPND, X11 and MIT
licences: permissive) with

    xkbcomp -w 0 -I/usr/share/X11/xkb -xkb us-src.xkb us.xkb

where `us-src.xkb` names `evdev+aliases(qwerty)`, `complete` types and compat, and `pc+us+inet(evdev)` symbols. On
the board it is installed at `/usr/share/rio/xkb/us.xkb`.
