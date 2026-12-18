package lines

import (
	"context"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

func TestSeqForms(t *testing.T) {
	want(t, run(t, "seq", "", "3"), "1\n2\n3\n", 0)
	want(t, run(t, "seq", "", "2", "4"), "2\n3\n4\n", 0)
	want(t, run(t, "seq", "", "10", "-3", "1"), "10\n7\n4\n1\n", 0)
	want(t, run(t, "seq", "", "-1"), "", 0)
	want(t, run(t, "seq", "", "5", "1"), "", 0)
	want(t, run(t, "seq", "", "-5", "-2", "-10"), "-5\n-7\n-9\n", 0)
	want(t, run(t, "seq", "", "-2", "0"), "-2\n-1\n0\n", 0)
}

func TestSeqFractions(t *testing.T) {
	want(t, run(t, "seq", "", "0", "0.1", "0.3"), "0.0\n0.1\n0.2\n0.3\n", 0)
	want(t, run(t, "seq", "", "1", "0.5", "2"), "1.0\n1.5\n2.0\n", 0)
	want(t, run(t, "seq", "", "0.1", "1"), "0.1\n", 0)
	want(t, run(t, "seq", "", "1", "-0.25", "0.5"), "1.00\n0.75\n0.50\n", 0)
	want(t, run(t, "seq", "", "1e3", "1e3"), "1000\n", 0)
	r := run(t, "seq", "", "0", "0.1", "1")
	if !strings.HasSuffix(r.Out, "0.9\n1.0\n") {
		t.Errorf("last step lost to rounding: %q", r.Out)
	}
}

func TestSeqOptions(t *testing.T) {
	want(t, run(t, "seq", "", "-s,", "3"), "1,2,3\n", 0)
	want(t, run(t, "seq", "", "-s:", "-w", "8", "10"), "08:09:10\n", 0)
	want(t, run(t, "seq", "", "-w", "-1", "1"), "-1\n00\n01\n", 0)
	want(t, run(t, "seq", "", "-w", "1", "0.5", "2"), "1.0\n1.5\n2.0\n", 0)
	want(t, run(t, "seq", "", "-w", "9", "0.5", "10"), "09.0\n09.5\n10.0\n", 0)
	want(t, run(t, "seq", "", "-f", "%g", "1234567", "1234567"), "1.23457e+06\n", 0)
	want(t, run(t, "seq", "", "-f", "x%05.1fy", "1", "2"), "x001.0y\nx002.0y\n", 0)
	want(t, run(t, "seq", "", "--format=%%%.2e", "1"), "%1.00e+00\n", 0)
	want(t, run(t, "seq", "", "-f", "%'.0f", "2"), "1\n2\n", 0)
	want(t, run(t, "seq", "", "--separator", "-1", "2"), "1-12\n", 0)
	want(t, run(t, "seq", "", "-s", " ", "--equal-width", "-2", "1"), "-2 -1 00 01\n", 0)
}

func TestSeqRefusals(t *testing.T) {
	for args, msg := range map[string]string{
		"abc":        "seq: invalid floating point argument: 'abc'\n",
		"nan":        "seq: invalid 'not-a-number' argument: 'nan'\n",
		"1 0 3":      "seq: invalid Zero increment value: '0'\n",
		"1 2 3 4":    "seq: extra operand '4'\n",
		"-f %d 1":    "seq: format '%d' has an unknown % directive\n",
		"-f x 1":     "seq: format 'x' has no % directive\n",
		"-f %f%f 1":  "seq: format '%f%f' has too many % directives\n",
		"-f %g -w 1": "seq: format string may not be specified when printing equal width strings\n",
		"-f %.2 1":   "seq: format '%.2' has an unknown % directive\n",
	} {
		r := run(t, "seq", "", strings.Fields(args)...)
		if r.Status != 1 || r.Err != msg+"Try 'seq --help' for more information.\n" || r.Out != "" {
			t.Errorf("%s: %+v", args, r)
		}
	}
	if r := run(t, "seq", ""); r.Status != 1 || !strings.HasPrefix(r.Err, "seq: missing operand\n") {
		t.Errorf("no operands: %+v", r)
	}
	if r := run(t, "seq", "", "-x", "3"); r.Status != 2 {
		t.Errorf("bad option: %+v", r)
	}
}

func TestSeqIntegersStopBeforeOverflow(t *testing.T) {
	want(t, run(t, "seq", "", "9223372036854775806", "9223372036854775807"), "9223372036854775806\n9223372036854775807\n", 0)
}

func TestSeqEndlessStopsWithTheContext(t *testing.T) {
	ctx, cancel := context.WithCancel(context.Background())
	out := &cancelAfter{limit: 1 << 16, cancel: cancel}
	st := seqTool{}.Run(ctx, &coreutils.Env{Stdout: out, Stderr: out}, []string{"inf"})
	if st != 0 || out.n < 1<<16 || !strings.HasPrefix(out.head, "1\n2\n3\n") {
		t.Errorf("status %d after %d bytes, %q", st, out.n, out.head)
	}
}

// cancelAfter is an output that cancels the run once limit bytes passed.
type cancelAfter struct {
	n, limit int
	head     string
	cancel   context.CancelFunc
}

// Write counts p, keeps the first bytes, and cancels past the limit.
func (c *cancelAfter) Write(p []byte) (int, error) {
	if c.head == "" {
		c.head = string(p[:min(len(p), 16)])
	}
	c.n += len(p)
	if c.n >= c.limit {
		c.cancel()
	}
	return len(p), nil
}
