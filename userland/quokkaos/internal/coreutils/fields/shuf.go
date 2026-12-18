package fields

import (
	"bufio"
	"context"
	crand "crypto/rand"
	"encoding/binary"
	"math/rand/v2" // nosemgrep: go.lang.security.audit.crypto.math_random.math-random-used -- shuf order is not security-relevant; the PCG is seeded from crypto/rand
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	shufUsage = "shuf [OPTION]... [FILE]\n  or:  shuf -e [OPTION]... [ARG]...\n  or:  shuf -i LO-HI [OPTION]..."
	// maxShufRange bounds the permutation of an -i range shuf will build
	// without -n or -r: each output costs a map entry, and the board has
	// little memory.
	maxShufRange = 1 << 24
)

// shufTool is shuf: it writes a random permutation of its input lines,
// its -e arguments or an -i range.
type shufTool struct{}

// Len is how many items there are.
func (l listItems) Len() uint64 { return uint64(len(l)) }

// Item is the i-th item.
func (l listItems) Item(i uint64) string { return l[i] }

// Len is how many numbers the range holds.
func (r rangeItems) Len() uint64 { return r.n }

// Item is the i-th number of the range, in decimal.
func (r rangeItems) Item(i uint64) string { return strconv.FormatUint(r.lo+i, 10) }

// Run shuffles. Randomness is math/rand/v2's PCG, seeded afresh each run.
func (shufTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseShufArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	limit, items, status := shufInput(ctx, env, o, operands)
	if status != 0 {
		return status
	}
	if err := checkShufSize(o, limit, items); err != nil {
		return reportErr(env, "shuf", err)
	}
	rng := newShufRand()
	err = withOutput(env, o.output, func(w *bufio.Writer) error {
		if o.repeat {
			return shufRepeat(ctx, w, rng, items, limit, o)
		}
		return shufPermute(ctx, w, rng, items, limit, o.delim)
	})
	if err != nil {
		return reportErr(env, "shuf", err)
	}
	return 0
}

// parseShufArgs reads shuf's options; -e with -i, and operands -i or a
// file cannot take, are usage errors.
func parseShufArgs(env *coreutils.Env, args []string) (shufOptions, []string, error) {
	fs := getopt.NewFlagSet("shuf", shufUsage, env.Stderr)
	var o shufOptions
	var zero bool
	output := optString{}
	boolOption(fs, &o.echo, "treat each ARG as an input line", "e", "echo")
	varOption(fs, &o.rangeArg, "treat each number LO through HI as an input line", "i", "input-range")
	varOption(fs, &o.count, "output at most COUNT lines", "n", "head-count")
	varOption(fs, &output, "write result to FILE instead of standard output", "o", "output")
	boolOption(fs, &o.repeat, "output lines can be repeated", "r", "repeat")
	boolOption(fs, &zero, "line delimiter is NUL, not newline", "z", "zero-terminated")
	operands, err := getopt.Parse(fs, args, "erz", "ino")
	if err != nil {
		return o, nil, err
	}
	o.output, o.delim = output.val, recordDelim(zero)
	if err := checkShufOperands(o, operands); err != nil {
		usageError(env, "shuf", err)
		return o, nil, getopt.ErrUsage
	}
	return o, operands, nil
}

// checkShufOperands refuses -e with -i, any operand with -i, and more
// than one file.
func checkShufOperands(o shufOptions, operands []string) error {
	switch {
	case o.echo && o.rangeArg.set:
		return errEchoAndRange
	case o.rangeArg.set && len(operands) > 0:
		return operandError{extra: true, operand: operands[0]}
	case !o.echo && len(operands) > 1:
		return operandError{extra: true, operand: operands[1]}
	}
	return nil
}

// shufInput is the count limit (-n; the maximum when none) and what to
// draw from; a status other than 0 has been reported.
func shufInput(ctx context.Context, env *coreutils.Env, o shufOptions, operands []string) (uint64, itemSet, int) {
	limit := uint64(1<<64 - 1)
	if o.count.set {
		n, err := strconv.ParseUint(o.count.val, 10, 64)
		if err != nil {
			return 0, nil, reportErr(env, "shuf", invalidValueError{"line count", o.count.val})
		}
		limit = n
	}
	switch {
	case o.echo:
		return limit, listItems(operands), 0
	case o.rangeArg.set:
		r, err := parseRange(o.rangeArg.val)
		if err != nil {
			return 0, nil, reportErr(env, "shuf", err)
		}
		return limit, r, 0
	}
	lines, status := readAllRecords(ctx, env, "shuf", operands, o.delim)
	return limit, listItems(lines), status
}

// checkShufSize refuses -r with nothing to repeat, and a permutation of a
// range too large to build.
func checkShufSize(o shufOptions, limit uint64, items itemSet) error {
	switch {
	case o.repeat && items.Len() == 0 && limit > 0:
		return errNoLines
	case !o.repeat && min(limit, items.Len()) > maxShufRange:
		return errMemoryExhausted
	}
	return nil
}

// shufRepeat writes limit items drawn with replacement (for ever without
// -n), until ctx ends.
func shufRepeat(ctx context.Context, w *bufio.Writer, rng *rand.Rand, items itemSet, limit uint64, o shufOptions) error {
	for i := uint64(0); i < limit && items.Len() > 0; i++ {
		if err := ctx.Err(); err != nil {
			return err
		}
		writeRecord(w, items.Item(rng.Uint64N(items.Len())), o.delim)
	}
	return nil
}

// shufPermute writes the first limit items of a uniform random
// permutation: a Fisher-Yates shuffle over a virtual array, whose swapped
// places alone are kept, so a range is never materialised.
func shufPermute(ctx context.Context, w *bufio.Writer, rng *rand.Rand, items itemSet, limit uint64, delim byte) error {
	n := items.Len()
	swapped := map[uint64]uint64{}
	at := func(i uint64) uint64 {
		if v, ok := swapped[i]; ok {
			return v
		}
		return i
	}
	for i := uint64(0); i < min(limit, n); i++ {
		if err := ctx.Err(); err != nil {
			return err
		}
		j := i + rng.Uint64N(n-i)
		vi, vj := at(i), at(j)
		swapped[j] = vi
		delete(swapped, i)
		writeRecord(w, items.Item(vj), delim)
	}
	return nil
}

// newShufRand is shuf's generator: a PCG seeded from crypto/rand, so the
// order cannot be predicted from the clock or a previous run. crypto/rand's
// Read never fails (since Go 1.24 it aborts the program instead).
func newShufRand() *rand.Rand {
	var seed [16]byte
	_, _ = crand.Read(seed[:])
	return rand.New(rand.NewPCG(binary.LittleEndian.Uint64(seed[:8]), binary.LittleEndian.Uint64(seed[8:]))) // #nosec G404 -- a shuffle, seeded from crypto/rand
}
