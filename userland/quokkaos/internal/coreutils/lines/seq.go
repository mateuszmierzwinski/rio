package lines

import (
	"context"
	"fmt"
	"math"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	seqUsage = "seq [-w] [-s SEP] [-f FORMAT] [FIRST [INCREMENT]] LAST"
	// seqPollEvery is how many numbers seq writes between looks at its
	// context: often enough to stop at once, rarely enough to cost nothing.
	seqPollEvery = 1024
)

// seqTool prints numbers from FIRST to LAST in steps of INCREMENT, one at a
// time as it goes: an endless range (seq inf) runs until its context ends
// and never holds more than one number.
type seqTool struct{}

// Run is seq.
func (seqTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "seq")
	o, nums, err := parseSeqArgs(env, args)
	if err != nil {
		return s.seqArgStatus(err)
	}
	r, err := parseSeqRange(nums)
	if err != nil {
		return s.seqArgStatus(err)
	}
	p := &seqPrinter{out: s.out, sep: o.separator, format: o.format}
	if o.format == "" && r.isInteger() {
		p.ints(ctx, r, o.equalWidth)
	} else {
		p.floats(ctx, r, o.equalWidth)
	}
	if p.printed {
		_ = s.out.WriteByte('\n')
	}
	return s.finish(0)
}

// seqArgStatus is 2 for an option getopt refused, otherwise 1 after
// printing the error and GNU's "Try 'seq --help'" line.
func (s *session) seqArgStatus(err error) int {
	status := s.argStatus(err)
	if status == 1 {
		_, _ = fmt.Fprintln(s.env.Stderr, "Try 'seq --help' for more information.")
	}
	return status
}

// parseSeqArgs reads seq's options and returns its number operands; a
// negative number is an operand, not an option.
func parseSeqArgs(env *coreutils.Env, args []string) (seqOptions, []string, error) {
	opts, nums := splitSeqArgs(args)
	fs := getopt.NewFlagSet("seq", seqUsage, env.Stderr)
	var o seqOptions
	stringFlag(fs, &o.separator, "s", "separator", "\n", "text between numbers")
	stringFlag(fs, &o.format, "f", "format", "", "printf floating point format")
	boolFlag(fs, &o.equalWidth, "w", "equal-width", "pad with leading zeros to equal width")
	rest, err := getopt.Parse(fs, opts, "w", "sf")
	if err != nil {
		return seqOptions{}, nil, err
	}
	nums = append(nums, rest...)
	return o, nums, o.check(nums)
}

// check refuses a wrong number of operands, -w with -f and a bad format,
// and translates a good one into Go's syntax.
func (o *seqOptions) check(nums []string) error {
	switch {
	case len(nums) == 0:
		return coreutils.ErrMissingOperand
	case len(nums) > 3:
		return fmt.Errorf("%w %s", coreutils.ErrExtraOperand, coreutils.QuoteAlways(nums[3]))
	case o.equalWidth && o.format != "":
		return ErrWidthAndFormat
	case o.format == "":
		return nil
	}
	f, err := translateSeqFormat(o.format)
	if err != nil {
		return fmt.Errorf("format %s %w", coreutils.QuoteAlways(o.format), err)
	}
	o.format = f
	return nil
}

// parseSeqRange reads LAST, FIRST LAST or FIRST INCREMENT LAST; FIRST and
// INCREMENT default to 1, and an increment of 0 is refused.
func parseSeqRange(nums []string) (seqRange, error) {
	args := [3]string{"1", "1", nums[len(nums)-1]}
	switch len(nums) {
	case 2:
		args[0] = nums[0]
	case 3:
		args[0], args[1] = nums[0], nums[1]
	}
	var v [3]float64
	for i, a := range args {
		var err error
		if v[i], err = parseSeqNumber(a); err != nil {
			return seqRange{}, err
		}
	}
	if v[1] == 0 {
		return seqRange{}, invalidValueError{what: "invalid Zero increment value", value: args[1], class: ErrZeroIncrement}
	}
	return seqRange{first: v[0], incr: v[1], last: v[2], firstArg: args[0], incrArg: args[1], lastArg: args[2]}, nil
}

// parseSeqNumber reads one operand; inf is a number, NaN is not.
func parseSeqNumber(a string) (float64, error) {
	v, err := strconv.ParseFloat(a, 64)
	if err != nil && !isNumberArg(a) {
		return 0, invalidValueError{what: "invalid floating point argument", value: a, class: ErrInvalidFloat}
	}
	if math.IsNaN(v) {
		return 0, invalidValueError{what: "invalid 'not-a-number' argument", value: a, class: ErrNotANumber}
	}
	return v, nil
}

// isInteger is whether all three operands are integers that fit 64 bits,
// which seq counts exactly rather than in floating point.
func (r seqRange) isInteger() bool {
	for _, a := range []string{r.firstArg, r.incrArg, r.lastArg} {
		if _, err := strconv.ParseInt(a, 10, 64); err != nil {
			return false
		}
	}
	return true
}

// ints prints an integer range exactly, zero-padded to the wider of FIRST
// and LAST with equalWidth, stopping before it would overflow.
func (p *seqPrinter) ints(ctx context.Context, r seqRange, equalWidth bool) {
	first, _ := strconv.ParseInt(r.firstArg, 10, 64)
	incr, _ := strconv.ParseInt(r.incrArg, 10, 64)
	last, _ := strconv.ParseInt(r.lastArg, 10, 64)
	width := 0
	if equalWidth {
		width = max(len(strconv.FormatInt(first, 10)), len(strconv.FormatInt(last, 10)))
	}
	ok := true
	for v, i := first, 0; ok && (incr > 0 && v <= last || incr < 0 && v >= last); i++ {
		if p.stopped(ctx, i) {
			return
		}
		p.print(fmt.Sprintf("%0*d", width, v))
		v, ok = addInt64(v, incr)
	}
}

// floats prints FIRST + i×INCREMENT for i = 0, 1, … (no running sum, so
// no drift) while it is within LAST. A last value past LAST only by
// rounding is still printed when it looks the same as LAST, as GNU's is.
func (p *seqPrinter) floats(ctx context.Context, r seqRange, equalWidth bool) {
	if p.format == "" {
		p.format = defaultSeqFormat(r, equalWidth)
	}
	for i := 0; !p.stopped(ctx, i); i++ {
		x := r.at(i)
		if r.beyond(x) {
			p.printIfLast(r, i)
			return
		}
		p.print(fmt.Sprintf(p.format, x))
	}
}

// beyond is whether x is past LAST in the direction of travel, or not a
// number at all (-inf + inf).
func (r seqRange) beyond(x float64) bool {
	return math.IsNaN(x) || r.incr > 0 && x > r.last || r.incr < 0 && x < r.last
}

// at is the i-th number of the range, FIRST + i×INCREMENT (FIRST itself
// for i = 0, even when INCREMENT is infinite).
func (r seqRange) at(i int) float64 {
	if i == 0 {
		return r.first
	}
	return r.first + float64(i)*r.incr
}

// printIfLast prints the i-th number, the first past LAST, when it formats
// as LAST does and not as the number before it did; never the 0th, which
// follows no printed number.
func (p *seqPrinter) printIfLast(r seqRange, i int) {
	if i == 0 {
		return
	}
	s := fmt.Sprintf(p.format, r.at(i))
	if s == fmt.Sprintf(p.format, r.last) && s != fmt.Sprintf(p.format, r.at(i-1)) {
		p.print(s)
	}
}

// stopped is whether to stop before the i-th number: the context has
// ended (looked at every seqPollEvery numbers) or the output has failed.
func (p *seqPrinter) stopped(ctx context.Context, i int) bool {
	if i%seqPollEvery == 0 && ctx.Err() != nil {
		return true
	}
	return writeErr(p.out) != nil
}

// print writes one number, after the separator unless it is the first.
func (p *seqPrinter) print(s string) {
	if p.printed {
		_, _ = p.out.WriteString(p.sep)
	}
	_, _ = p.out.WriteString(s)
	p.printed = true
}

// defaultSeqFormat is GNU's format when -f is not given: as many decimals
// as FIRST or INCREMENT has (%g when either has an exponent), zero-padded
// to the wider of FIRST and LAST with equalWidth.
func defaultSeqFormat(r seqRange, equalWidth bool) string {
	fa, fi := fracDigits(r.firstArg), fracDigits(r.incrArg)
	if fa < 0 || fi < 0 {
		return "%.6g"
	}
	prec := max(fa, fi)
	if !equalWidth {
		return fmt.Sprintf("%%.%df", prec)
	}
	width := max(len(fmt.Sprintf("%.*f", prec, r.first)), len(fmt.Sprintf("%.*f", prec, r.last)))
	return fmt.Sprintf("%%0%d.%df", width, prec)
}
