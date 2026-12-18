package sysinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestPrintf(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(printfTool{}, "", "%s=%d\n", "a", "1", "b", "2"), "a=1\nb=2\n", "", 0)
	expect(t, b.Run(printfTool{}, "", "--", "%05.1f|%x\n", "3.14159", "255"), "003.1|ff\n", "", 0)
	expect(t, b.Run(printfTool{}, "", `%b|%q\n`, `a\tb`, "x y"), "a\tb|'x y'\n", "", 0)
	expect(t, b.Run(printfTool{}, "", `\101\n`), "A\n", "", 0)
}

func TestPrintfErrors(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(printfTool{}, ""), "", "printf: missing operand\nTry 'printf --help' for more information.\n", 1)
	expect(t, b.Run(printfTool{}, "", "%d\n", "zz"), "0\n", "printf: zz: invalid number\n", 1)
	r := b.Run(printfTool{}, "", "%y")
	if r.Status != 1 || r.Err == "" {
		t.Errorf("a bad conversion: %+v", r)
	}
}
