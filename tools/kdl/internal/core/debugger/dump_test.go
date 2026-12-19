package debugger

import (
	"context"
	"errors"
	"slices"
	"testing"
)

const helpText = `command name=help help="list the commands"
command name=bt help="bt [tid]: calls"
command name=pvr_regs help="the GPU's registers"
command name=pvr_mmu help="pvr_mmu <address>: one walk"
`

func TestDumpAsksForEverythingAndTheDriversOwn(t *testing.T) {
	b := &fakeBoard{answers: map[string]string{"help": helpText, "bt": "bt n=0 pc=0x1 at=f+0x1\n", "pvr_regs": "reg id=1\n"}}
	d, err := New(b, testConfig).Dump(context.Background())
	if err != nil || len(d.Answers) != len(standardCommands)+1 {
		t.Fatalf("Dump: %d answers, %v", len(d.Answers), err)
	}
	if !slices.Contains(b.commands, "pvr_regs") || slices.Contains(b.commands, "pvr_mmu") || slices.Contains(b.commands, "cont") {
		t.Errorf("commands: %q", b.commands)
	}
}

func TestDumpKeepsWhatItGot(t *testing.T) {
	b := &fakeBoard{answers: map[string]string{"help": helpText, "threads": "RAW:KDL> threads\nthr\nKDL_END rc=0\n"}}
	d, err := New(b, testConfig).Dump(context.Background())
	if !errors.Is(err, ErrNotRecord) || len(d.Answers) != len(standardCommands) {
		t.Fatalf("Dump: %d answers, %v", len(d.Answers), err)
	}
}

func TestDumpNobodyThere(t *testing.T) {
	if _, err := New(&fakeBoard{deaf: true}, testConfig).Dump(context.Background()); !errors.Is(err, ErrNoDebugger) {
		t.Fatalf("err = %v", err)
	}
}
