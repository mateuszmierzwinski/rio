package main

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/codec"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fields"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fileinfo"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/fileops"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/lines"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/sysinfo"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/grep"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/sed"
)

// Every package contributes, and no two claim one name: a later package
// silently replacing an earlier one's command is what this catches.
func TestEveryCommandIsThereOnce(t *testing.T) {
	seen := map[string]int{}
	for _, set := range []map[string]coreutils.Tool{lines.Tools(), fields.Tools(), codec.Tools(), fileinfo.Tools(),
		fileops.Tools(), sysinfo.Tools(), grep.Tools(), sed.Tools()} {
		for n := range set {
			seen[n]++
		}
	}
	for n, c := range seen {
		if c > 1 {
			t.Errorf("%s is claimed by %d packages", n, c)
		}
	}
	all := allTools()
	for _, want := range []string{"ls", "cat", "wc", "nl", "grep", "sort", "sed", "hostname", "date", "cp", "sha256sum",
		"head", "tail", "egrep", "uname", "id", "expr", "od", "dd"} {
		if all[want] == nil {
			t.Errorf("%s is missing", want)
		}
	}
}
