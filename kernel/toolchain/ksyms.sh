#!/usr/bin/env bash
# The kernel's own symbol table, as assembly (core/ksyms.h, plan K3.7).
#
#   ksyms.sh <nm> <linked kernel> > ksyms.S     the functions of that link
#   ksyms.sh                      > ksyms.S     an empty table, for the first link
#
# The first link has no symbols to give yet; its code is where the second
# link's will be, because .text comes before the table in the image.
set -euo pipefail

{ if [ $# -eq 2 ]; then "$1" -n "$2"; fi; } | LC_ALL=C awk -v wanted="$#" '
    BEGIN { offset = 0; n = 0 }
    function at(hex) {
        if (length(hex) != 16 || substr(hex, 1, 8) != "ffffffc0") {
            print "ksyms: " hex " is outside the image" > "/dev/stderr"; failed = 1; exit 1
        }
        return "0x" substr(hex, 9) " - 0x200000"
    }
    $3 == "__text_end" { end = at($1); ended = $1; next }
    # Functions, and the labels of the assembly; one name per address.
    end == "" && $2 ~ /^[tT]$/ && $3 !~ /^(\.L|\$|__kernel_start$)/ {
        if ($1 == last) next
        last = $1; place[n] = at($1); name[n++] = $3
    }
    END {
        if (failed) exit 1
        if (wanted && (n == 0 || end == "")) { print "ksyms: no functions, or no __text_end" > "/dev/stderr"; exit 1 }
        print "    .section .rodata.ksyms, \"a\""
        print "    .globl ksyms_count, ksyms_text_end, ksyms_entries, ksyms_names"
        print "    .balign 4"
        print "ksyms_count:\n    .word " n + 0
        print "ksyms_text_end:\n    .word " (end == "" ? 0 : end)
        print "ksyms_entries:"
        for (i = 0; i < n; i++) { print "    .word " place[i] ", " offset + 0; offset += length(name[i]) + 1 }
        print "ksyms_names:"
        for (i = 0; i < n; i++) print "    .asciz \"" name[i] "\""
        print "    .byte 0"
        print "    .section .note.GNU-stack, \"\", @progbits"
    }'
