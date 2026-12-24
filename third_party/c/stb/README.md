# stb_truetype (v1.26), vendored (plan E4.2)

Sean Barrett's single-file TrueType rasteriser, used by `userland/ui/canvas` for text. It is offered under a choice
of two licences (the end of the file): **RIO takes ALTERNATIVE A, the MIT License**. Copied unchanged from
`$MONOREPO/src/c/jamxsession/third_party/stb`.

# stb_image (v2.30), vendored (plan E4.13)

Sean Barrett's single-file image decoder, used by `userland/ui/displayd` to read a wallpaper somebody chose (PNG and
JPEG). The same choice of two licences (the end of the file): **RIO takes ALTERNATIVE A, the MIT License**. Copied
unchanged from `$MONOREPO/src/c/purple_engine/third_party/stb` (sha256 `594c2fe35d49...`).

It decodes files a person points at, so it is built with only the formats wanted (`STBI_ONLY_PNG`, `STBI_ONLY_JPEG`),
without its file reading (`STBI_NO_STDIO`: displayd reads the file itself, bounded), and with pictures past 8192
pixels a side refused (`STBI_MAX_DIMENSIONS`).
