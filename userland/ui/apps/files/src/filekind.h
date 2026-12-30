/* filekind — what a file is, told from its first bytes as file(1) tells it
 * (plan E5.8), so that a film named notes.txt is still a film. Pure: the
 * caller reads the bytes, nothing here opens a file or keeps memory.
 *
 * The bytes come from a disk somebody else wrote and are trusted for
 * nothing: every length and offset a format states is held inside the
 * buffer given, and a format cut short is only ever a weaker answer.
 *
 * Written from the formats' published specifications; no part of libmagic. */
#ifndef RIO_FILEKIND_H
#define RIO_FILEKIND_H

#include <stddef.h>
#include <stdint.h>

/* The bytes worth reading from a file's start. A buffer shorter than this is
 * taken to be the whole file; one this long or longer may end in the middle
 * of a character and still be text. */
#define FILEKIND_PEEK 4096u

enum filekind {
    FILEKIND_UNKNOWN, /* bytes nothing here knows: binary data */
    FILEKIND_EMPTY,
    FILEKIND_PNG,
    FILEKIND_JPEG,
    FILEKIND_GIF,
    FILEKIND_BMP,
    FILEKIND_WEBP,
    FILEKIND_TIFF,
    FILEKIND_SVG,
    FILEKIND_ICO,
    FILEKIND_WAV,
    FILEKIND_MP3,
    FILEKIND_FLAC,
    FILEKIND_OGG, /* an Ogg stream whose codec is neither of the two below */
    FILEKIND_OGG_VORBIS,
    FILEKIND_OGG_OPUS,
    FILEKIND_MIDI,
    FILEKIND_MP4,
    FILEKIND_M4A,
    FILEKIND_MOV,
    FILEKIND_MATROSKA,
    FILEKIND_WEBM,
    FILEKIND_AVI,
    FILEKIND_MPEG_TS,
    FILEKIND_H264,
    FILEKIND_PDF,
    FILEKIND_ZIP,
    FILEKIND_ODF,
    FILEKIND_OOXML,
    FILEKIND_EPUB,
    FILEKIND_JAR,
    FILEKIND_GZIP,
    FILEKIND_BZIP2,
    FILEKIND_XZ,
    FILEKIND_ZSTD,
    FILEKIND_7Z,
    FILEKIND_TAR,
    FILEKIND_ELF_RISCV64,
    FILEKIND_ELF_RISCV32,
    FILEKIND_ELF_X86_64,
    FILEKIND_ELF_AARCH64,
    FILEKIND_ELF_ARM,
    FILEKIND_ELF_X86,
    FILEKIND_ELF_OTHER, /* another machine, or a header cut before it says */
    FILEKIND_SCRIPT_SHELL,
    FILEKIND_SCRIPT_PYTHON,
    FILEKIND_SCRIPT_PERL,
    FILEKIND_SCRIPT_RUBY,
    FILEKIND_SCRIPT_NODE,
    FILEKIND_SCRIPT_LUA,
    FILEKIND_SCRIPT_OTHER, /* a "#!" line naming some other interpreter */
    FILEKIND_HTML,
    FILEKIND_XML,
    FILEKIND_JSON,
    FILEKIND_TEXT_UTF8,
    FILEKIND_TEXT_UTF16,
    FILEKIND_TEXT_ASCII,
    FILEKIND_COUNT /* how many kinds there are; not a kind */
};

/* What a kind is for, which is what chooses the program that opens it. */
enum filekind_family {
    FILEKIND_FAMILY_OTHER,
    FILEKIND_FAMILY_PICTURE,
    FILEKIND_FAMILY_SOUND,
    FILEKIND_FAMILY_FILM,
    FILEKIND_FAMILY_DOCUMENT,
    FILEKIND_FAMILY_ARCHIVE,
    FILEKIND_FAMILY_PROGRAM,
    FILEKIND_FAMILY_SCRIPT,
    FILEKIND_FAMILY_TEXT
};

/* The kind of the file that starts with these n bytes (FILEKIND_PEEK of them
 * is plenty; fewer only when the file is shorter). Always one of the kinds
 * above, never FILEKIND_COUNT; FILEKIND_EMPTY for n of 0, when bytes may be
 * NULL. Reads bytes[0..n) and nothing else. */
enum filekind filekind_of(const uint8_t *bytes, size_t n);

/* A kind in a few words for Details ("PNG picture", "MPEG-4 film", "plain
 * text"). Never NULL: a number that is no kind reads as unknown data. */
const char *filekind_text(enum filekind kind);

/* The family a kind belongs to; FILEKIND_FAMILY_OTHER for a number that is
 * no kind. */
enum filekind_family filekind_family_of(enum filekind kind);

#endif
