# Lua 5.4.7, vendored (plan E5.24)

The Lua interpreter, used by the GPIO Manager to run a person's `init()` and `loop()` (`userland/ui/apps/gpio`).
MIT licence (`LICENSE`, the notice at the end of `lua.h`). Copied unchanged from `https://www.lua.org/ftp/lua-5.4.7.tar.gz`
(sha256 `9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30`): its `src/`, less the two programs
`lua.c` and `luac.c`.

It runs what a person typed, so the program that embeds it opens only the libraries it means to give (no `io`, no
`os`, no `package`, no `debug`) and counts instructions so a loop that never returns can be stopped.
