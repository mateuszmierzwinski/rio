package fields

import (
	"context"
	"errors"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	trUsage = "tr [OPTION]... SET1 [SET2]"
	// trBlock is how much tr reads at a time: it streams, holding no more
	// however long a line is.
	trBlock = 64 << 10
)

// trTool is tr: it translates, deletes or squeezes bytes of standard input.
type trTool struct{}

// Run builds the table from the SETs, then streams standard input through it.
func (trTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, sets, err := parseTrArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	t, err := buildTrTable(o, sets)
	if err != nil {
		return reportErr(env, "tr", err)
	}
	if err := streamTr(ctx, env, t); err != nil {
		return reportErr(env, "tr", err)
	}
	return 0
}

// parseTrArgs reads tr's options and checks it has the SETs they need.
func parseTrArgs(env *coreutils.Env, args []string) (trOptions, []string, error) {
	fs := getopt.NewFlagSet("tr", trUsage, env.Stderr)
	var o trOptions
	boolOption(fs, &o.complement, "use the complement of SET1", "c", "C", "complement")
	boolOption(fs, &o.del, "delete characters in SET1, do not translate", "d", "delete")
	boolOption(fs, &o.squeeze, "replace each sequence of a repeated character in the last SET with one", "s",
		"squeeze-repeats")
	boolOption(fs, &o.truncate, "first truncate SET1 to length of SET2", "t", "truncate-set1")
	sets, err := getopt.Parse(fs, args, "cCdst", "")
	if err != nil {
		return o, nil, err
	}
	if err := checkTrOperands(o, sets); err != nil {
		usageError(env, "tr", err)
		return o, nil, getopt.ErrUsage
	}
	return o, sets, nil
}

// checkTrOperands is GNU tr's rule on how many SETs each mode takes.
func checkTrOperands(o trOptions, sets []string) error {
	want := 2
	note := "Two strings must be given when translating."
	switch {
	case o.del && o.squeeze:
		note = "Two strings must be given when both deleting and squeezing repeats."
	case o.del:
		want, note = 1, "Only one string may be given when deleting without squeezing repeats."
	case o.squeeze && len(sets) == 1:
		want = 1
	}
	switch {
	case len(sets) == 0:
		return operandError{}
	case len(sets) < want:
		return operandError{operand: sets[len(sets)-1], note: note}
	case len(sets) > want:
		return operandError{extra: true, operand: sets[want], note: noteIf(want == 1 && o.del, note)}
	}
	return nil
}

// noteIf is note when cond holds, else "".
func noteIf(cond bool, note string) string {
	if cond {
		return note
	}
	return ""
}

// buildTrTable is the work for every byte that the options and SETs ask.
func buildTrTable(o trOptions, sets []string) (*trTable, error) {
	set1, err := parseSet1(sets[0], o.complement)
	if err != nil {
		return nil, err
	}
	t := newTrTable()
	if len(sets) == 1 {
		markBytes(&t.del, set1, o.del)
		markBytes(&t.squeeze, set1, o.squeeze)
		return t, nil
	}
	set2, err := parseSet2(sets[1], len(set1), !o.del)
	if err != nil {
		return nil, err
	}
	if o.del {
		markBytes(&t.del, set1, true)
	} else if err := t.translate(set1, set2, o.truncate); err != nil {
		return nil, err
	}
	markBytes(&t.squeeze, set2, o.squeeze)
	return t, nil
}

// newTrTable is a table changing nothing.
func newTrTable() *trTable {
	t := &trTable{}
	for c := range t.xlat {
		t.xlat[c] = byte(c)
	}
	return t
}

// parseSet1 is SET1's characters, complemented with -c; a [c*] fill is refused.
func parseSet1(s string, complement bool) ([]byte, error) {
	tokens, err := parseSet(s)
	if err != nil {
		return nil, err
	}
	if fillCount(tokens) > 0 {
		return nil, errFillInSet1
	}
	set := expandSet(tokens, 0)
	if complement {
		set = complementBytes(set)
	}
	return set, nil
}

// parseSet2 is SET2's characters, a fill making it as long as SET1; when
// translating only the upper and lower classes may appear.
func parseSet2(s string, set1Len int, translating bool) ([]byte, error) {
	tokens, err := parseSet(s)
	switch {
	case err != nil:
		return nil, err
	case fillCount(tokens) > 1:
		return nil, errMultipleFill
	case translating && !onlyCaseClasses(tokens):
		return nil, errSet2Class
	}
	return expandSet(tokens, set1Len), nil
}

// translate maps each byte of set1 to the byte at its place in set2: SET1
// cut to SET2's length with -t, else SET2 padded with its last byte. A
// byte listed twice in SET1 takes its last mapping, as GNU's.
func (t *trTable) translate(set1, set2 []byte, truncate bool) error {
	switch {
	case truncate:
		set1 = set1[:min(len(set1), len(set2))]
	case len(set2) == 0 && len(set1) > 0:
		return errEmptySet2
	}
	for i, c := range set1 {
		t.xlat[c] = set2[min(i, len(set2)-1)]
	}
	return nil
}

// markBytes sets table[c] for every c of set, when on.
func markBytes(table *[256]bool, set []byte, on bool) {
	if !on {
		return
	}
	for _, c := range set {
		table[c] = true
	}
}

// apply runs in through the table, appending to out; last is the byte
// written before (-1 for none), which squeezing needs across blocks.
func (t *trTable) apply(in, out []byte, last int) ([]byte, int) {
	for _, c := range in {
		if t.del[c] {
			continue
		}
		c = t.xlat[c]
		if t.squeeze[c] && int(c) == last {
			continue
		}
		out = append(out, c)
		last = int(c)
	}
	return out, last
}

// streamTr copies standard input to standard output through t, a block
// at a time, until the end or ctx ends.
func streamTr(ctx context.Context, env *coreutils.Env, t *trTable) error {
	in, out := make([]byte, trBlock), make([]byte, 0, trBlock)
	last := -1
	for {
		if err := ctx.Err(); err != nil {
			return err
		}
		n, err := env.Stdin.Read(in)
		out, last = t.apply(in[:n], out[:0], last)
		if _, werr := env.Stdout.Write(out); werr != nil {
			return werr
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
	}
}
