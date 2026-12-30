/* A small genuine beginning of a file of every kind filekind knows, shared
 * by its two tests: filekind_test.c checks each is told for what it is,
 * filekind_cve_test.c cuts and spoils them. Hand-made from the formats'
 * headers; none is a whole playable file. */
#ifndef RIO_FILEKIND_SAMPLES_H
#define RIO_FILEKIND_SAMPLES_H

#include "filekind.h"

struct filekind_sample {
    const char *name;
    enum filekind kind;
    const uint8_t *bytes;
    size_t n;
};

/* A sample written as a string (its closing NUL is not part of it), and one
 * kept as an array because most of it is zeros. */
#define WRITTEN(name, kind, bytes) {name, kind, (const uint8_t *)(bytes), sizeof(bytes) - 1}
#define ARRAY(name, kind, array) {name, kind, array, sizeof(array)}

/* A ZIP entry's 30-byte header: stored, sizes given as one byte each. */
#define ZIP_ENTRY(size, name_length) "PK\3\4" "\x14\0\0\0\0\0\0\0\0\0" "\0\0\0\0" size "\0\0\0" size "\0\0\0" name_length "\0" "\0\0"

/* An ELF header's first 20 bytes, least significant byte first. */
#define ELF_HEAD(class, machine) "\x7F" "ELF" class "\1\1\0" "\0\0\0\0\0\0\0\0" "\2\0" machine "\0"

/* An Ogg page header that begins a stream, with one packet of `length`. */
#define OGG_PAGE(length) "OggS\0\2" "\0\0\0\0\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\1" length

/* A tar's first block: a member's name, and the mark at byte 257. */
static const uint8_t sample_tar[512] = {[0] = 'n', 'o', 't', 'e', 's', '.', 't', 'x', 't', [257] = 'u', 's', 't', 'a', 'r', 0, '0', '0'};

/* Three transport stream packets (the PAT's id), 188 bytes each. */
static const uint8_t sample_ts[564] = {[0] = 0x47, 0x40, 0x00, 0x10, [188] = 0x47, 0x40, 0x00, 0x11, [376] = 0x47, 0x40, 0x00, 0x12};

/* Three MPEG-1 Layer III frames, 128 kbit/s at 44.1 kHz: 417 bytes each. */
static const uint8_t sample_mp3_frames[838] = {[0] = 0xFF, 0xFB, 0x90, 0x00, [417] = 0xFF, 0xFB, 0x90, 0x00, [834] = 0xFF, 0xFB, 0x90, 0x00};

static const struct filekind_sample filekind_samples[] = {
    WRITTEN("unknown", FILEKIND_UNKNOWN, "\0\1\2\3\4\5\6\7"),
    WRITTEN("empty", FILEKIND_EMPTY, ""),
    WRITTEN("png", FILEKIND_PNG, "\x89PNG\r\n\x1A\n\0\0\0\rIHDR\0\0\0\1\0\0\0\1\x08\2\0\0\0"),
    WRITTEN("jpeg", FILEKIND_JPEG, "\xFF\xD8\xFF\xE0\0\x10JFIF\0\1\1\0\0\1\0\1\0\0"),
    WRITTEN("gif", FILEKIND_GIF, "GIF89a\1\0\1\0\0\0\0;"),
    WRITTEN("gif87", FILEKIND_GIF, "GIF87a\1\0\1\0\0\0\0;"),
    WRITTEN("bmp", FILEKIND_BMP, "BM\x46\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\1\0\0\0\1\0\0\0\1\0\x18\0"),
    WRITTEN("webp", FILEKIND_WEBP, "RIFF\x1A\0\0\0WEBPVP8 \x0E\0\0\0"),
    WRITTEN("tiff-le", FILEKIND_TIFF, "II*\0\x08\0\0\0"),
    WRITTEN("tiff-be", FILEKIND_TIFF, "MM\0*\0\0\0\x08"),
    WRITTEN("svg", FILEKIND_SVG, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1\"/>\n"),
    WRITTEN("svg-bare", FILEKIND_SVG, "<svg xmlns=\"http://www.w3.org/2000/svg\"><rect width=\"1\" height=\"1\"/></svg>"),
    WRITTEN("ico", FILEKIND_ICO, "\0\0\1\0\1\0" "\x10\x10\0\0\1\0\x20\0" "\x30\0\0\0" "\x16\0\0\0"),
    WRITTEN("wav", FILEKIND_WAV, "RIFF\x24\0\0\0WAVEfmt \x10\0\0\0\1\0\2\0"),
    WRITTEN("mp3-id3", FILEKIND_MP3, "ID3\4\0\0\0\0\0\x0A" "TIT2\0\0\0\0\0\0"),
    ARRAY("mp3-frames", FILEKIND_MP3, sample_mp3_frames),
    WRITTEN("flac", FILEKIND_FLAC, "fLaC\0\0\0\x22\x10\0\x10\0"),
    WRITTEN("ogg", FILEKIND_OGG, OGG_PAGE("\x07") "\x80theora"),
    WRITTEN("ogg-vorbis", FILEKIND_OGG_VORBIS, OGG_PAGE("\x1E") "\x01vorbis\0\0\0\0\2"),
    WRITTEN("ogg-opus", FILEKIND_OGG_OPUS, OGG_PAGE("\x13") "OpusHead\1\2"),
    WRITTEN("midi", FILEKIND_MIDI, "MThd\0\0\0\6\0\1\0\1\0\x60MTrk"),
    WRITTEN("mp4", FILEKIND_MP4, "\0\0\0\x18" "ftypisom\0\0\2\0isommp41"),
    WRITTEN("m4a", FILEKIND_M4A, "\0\0\0\x1C" "ftypM4A \0\0\0\0M4A mp42isom"),
    WRITTEN("m4a-compatible", FILEKIND_M4A, "\0\0\0\x18" "ftypmp42\0\0\0\0mp42M4A "),
    WRITTEN("mov", FILEKIND_MOV, "\0\0\0\x14" "ftypqt  \0\0\0\0qt  "),
    WRITTEN("mov-atoms", FILEKIND_MOV, "\0\0\0\x08wide\0\0\x10\0mdat"),
    WRITTEN("matroska", FILEKIND_MATROSKA, "\x1A\x45\xDF\xA3\x8F\x42\x86\x81\x01\x42\x82\x88matroska"),
    WRITTEN("webm", FILEKIND_WEBM, "\x1A\x45\xDF\xA3\x8B\x42\x86\x81\x01\x42\x82\x84webm"),
    WRITTEN("avi", FILEKIND_AVI, "RIFF\x24\0\0\0AVI LIST"),
    ARRAY("mpeg-ts", FILEKIND_MPEG_TS, sample_ts),
    WRITTEN("h264-sps", FILEKIND_H264, "\0\0\0\1\x67\x42\0\x1E\0\0\0\1\x68\xCE\x3C\x80"),
    WRITTEN("h264-delimiter", FILEKIND_H264, "\0\0\1\x09\xF0\0\0\1\x67\x42\0\x1E"),
    WRITTEN("pdf", FILEKIND_PDF, "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n1 0 obj\n"),
    WRITTEN("zip", FILEKIND_ZIP, ZIP_ENTRY("\2", "\5") "a.txt" "hi"),
    WRITTEN("zip-of-nothing", FILEKIND_ZIP, "PK\5\6\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"),
    WRITTEN("odf", FILEKIND_ODF, ZIP_ENTRY("\x27", "\x08") "mimetype" "application/vnd.oasis.opendocument.text"),
    WRITTEN("ooxml", FILEKIND_OOXML, ZIP_ENTRY("\0", "\x13") "[Content_Types].xml"),
    WRITTEN("epub", FILEKIND_EPUB, ZIP_ENTRY("\x14", "\x08") "mimetype" "application/epub+zip"),
    WRITTEN("jar", FILEKIND_JAR, ZIP_ENTRY("\0", "\x09") "META-INF/" ZIP_ENTRY("\0", "\x14") "META-INF/MANIFEST.MF"),
    WRITTEN("gzip", FILEKIND_GZIP, "\x1F\x8B\x08\0\0\0\0\0\0\3"),
    WRITTEN("bzip2", FILEKIND_BZIP2, "BZh9" "\x31\x41\x59\x26\x53\x59\0\0"),
    WRITTEN("bzip2-of-nothing", FILEKIND_BZIP2, "BZh9" "\x17\x72\x45\x38\x50\x90\0\0\0\0"),
    WRITTEN("xz", FILEKIND_XZ, "\xFD" "7zXZ\0\0\4"),
    WRITTEN("zstd", FILEKIND_ZSTD, "\x28\xB5\x2F\xFD\x24\0"),
    WRITTEN("7z", FILEKIND_7Z, "7z\xBC\xAF\x27\x1C\0\4"),
    ARRAY("tar", FILEKIND_TAR, sample_tar),
    WRITTEN("elf-riscv64", FILEKIND_ELF_RISCV64, ELF_HEAD("\2", "\xF3")),
    WRITTEN("elf-riscv32", FILEKIND_ELF_RISCV32, ELF_HEAD("\1", "\xF3")),
    WRITTEN("elf-x86-64", FILEKIND_ELF_X86_64, ELF_HEAD("\2", "\x3E")),
    WRITTEN("elf-aarch64", FILEKIND_ELF_AARCH64, ELF_HEAD("\2", "\xB7")),
    WRITTEN("elf-arm", FILEKIND_ELF_ARM, ELF_HEAD("\1", "\x28")),
    WRITTEN("elf-x86", FILEKIND_ELF_X86, ELF_HEAD("\1", "\3")),
    WRITTEN("elf-other", FILEKIND_ELF_OTHER, ELF_HEAD("\2", "\x16")),
    WRITTEN("script-shell", FILEKIND_SCRIPT_SHELL, "#!/bin/sh\necho hello\n"),
    WRITTEN("script-python", FILEKIND_SCRIPT_PYTHON, "#!/usr/bin/env python3\nprint(1)\n"),
    WRITTEN("script-perl", FILEKIND_SCRIPT_PERL, "#!/usr/bin/perl -w\nprint 1;\n"),
    WRITTEN("script-ruby", FILEKIND_SCRIPT_RUBY, "#! /usr/bin/ruby\nputs 1\n"),
    WRITTEN("script-node", FILEKIND_SCRIPT_NODE, "#!/usr/bin/env -S node --harmony\nconsole.log(1)\n"),
    WRITTEN("script-lua", FILEKIND_SCRIPT_LUA, "#!/usr/bin/lua5.4\nprint(1)\n"),
    WRITTEN("script-other", FILEKIND_SCRIPT_OTHER, "#!/usr/bin/gnuplot\nplot sin(x)\n"),
    WRITTEN("html", FILEKIND_HTML, "<!DOCTYPE html>\n<html><head><title>t</title></head></html>\n"),
    WRITTEN("xml", FILEKIND_XML, "<?xml version=\"1.0\"?>\n<note><to>Matt</to></note>\n"),
    WRITTEN("json", FILEKIND_JSON, "{\n  \"name\": \"rio\",\n  \"harts\": 4\n}\n"),
    WRITTEN("utf8", FILEKIND_TEXT_UTF8, "Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 g\xC4\x99\xC5\x9Bl\xC4\x85 ja\xC5\xBA\xC5\x84 \xE2\x82\xAC \xF0\x9F\x99\x82\n"),
    WRITTEN("utf16", FILEKIND_TEXT_UTF16, "\xFF\xFEh\0i\0\n\0"),
    WRITTEN("ascii", FILEKIND_TEXT_ASCII, "The quick brown fox\njumps over the lazy dog.\n"),
};

#define FILEKIND_SAMPLES (sizeof filekind_samples / sizeof filekind_samples[0])

#endif
