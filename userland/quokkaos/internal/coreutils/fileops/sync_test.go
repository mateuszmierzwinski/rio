package fileops

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestSync(t *testing.T) {
	b := coretest.NewBench()
	b.FS.WriteFile("/f", "", 0o644)
	want(t, b.Run(syncTool{}, "", "-d", "/f"), 0, "", "")
	if !b.Sys.Synced {
		t.Fatal("not synced")
	}
	b.Sys.Synced = false
	want(t, b.Run(syncTool{}, "", "/none"), 1, "", "sync: error opening '/none': No such file or directory\n")
	if !b.Sys.Synced {
		t.Fatal("a missing operand stopped the sync")
	}
	wantStatus(t, b.Run(syncTool{}, "", "-x"), 2)
}
