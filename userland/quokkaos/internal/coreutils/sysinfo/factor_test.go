package sysinfo

import (
	"context"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestFactor(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(factorTool{}, "", "0", "1", "4", "97", "18446744073709551615", "1000000007000000063"),
		"0:\n1:\n4: 2 2\n97: 97\n18446744073709551615: 3 5 17 257 641 65537 6700417\n"+
			"1000000007000000063: 19 14389 320389 11416637\n", "", 0)
	expect(t, b.Run(factorTool{}, "", "-h", "72", "+5"), "72: 2^3 3^2\n5: 5\n", "", 0)
	expect(t, b.Run(factorTool{}, "12 18446744073709551557\n 9\n"), "12: 2 2 3\n18446744073709551557: 18446744073709551557\n9: 3 3\n", "", 0)
}

func TestFactorErrors(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(factorTool{}, "", "6", "x", "18446744073709551616"), "6: 2 3\n",
		"factor: 'x' is not a valid positive integer\nfactor: '18446744073709551616' is not a valid positive integer\n", 1)
	expect(t, b.Run(factorTool{}, "", "--", "-3"), "", "*", 1)
	expect(t, b.Run(factorTool{}, "", "-q"), "", "*", 2)
}

func TestFactorStopsWhenCancelled(t *testing.T) {
	b := coretest.NewBench()
	ctx, cancel := context.WithCancel(context.Background())
	cancel()
	var out strings.Builder
	env := &coreutils.Env{Stdin: strings.NewReader("4\n6\n"), Stdout: &out, Stderr: &strings.Builder{}, FS: b.FS, Sys: b.Sys}
	(factorTool{}).Run(ctx, env, nil)
	if out.Len() != 0 {
		t.Errorf("factored after ^C: %q", out.String())
	}
}
