package codec

import (
	"context"
	"flag"
	"math"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// od's defaults and limits.
const (
	odUsage         = "od [-A RADIX] [-t TYPE]... [-bcdox] [-j SKIP] [-N COUNT] [-w[BYTES]] [-v] [FILE]..."
	defaultODWidth  = 16
	bareWidthValue  = "32" // -w alone, GNU's
	maxODWidth      = 1 << 20
	defaultODType   = "o2"
	defaultODRadix  = "o"
	odNameInReports = "od"
)

// odShortcutTypes maps -b -c -d -o -x to their -t types.
var odShortcutTypes = map[string]string{"b": "o1", "c": "c", "d": "u2", "o": "o2", "x": "x2"}

// odTool is od: its input dumped in octal, decimal, hex or as characters.
type odTool struct{}

// Run dumps the input.
func (odTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, err := parseOdArgs(env, args)
	if err != nil {
		return reportArgError(env, odNameInReports, err)
	}
	return newDumper(ctx, env, o).run()
}

// parseOdArgs reads the command line and works out the line layout.
func parseOdArgs(env *coreutils.Env, args []string) (odOptions, error) {
	a := odArgs{radix: defaultODRadix}
	fs := getopt.NewFlagSet("od", odUsage, env.Stderr)
	defineOdFlags(fs, &a)
	files, err := getopt.Parse(fs, expandBareWidth(args), "bcdoxv", "AtjNw")
	if err != nil {
		return odOptions{}, err
	}
	o, err := buildOdOptions(a, files)
	if err != nil {
		return o, err
	}
	if warning := layoutOd(&o); warning != "" {
		printMessage(env, odNameInReports, warning)
	}
	return o, nil
}

// defineOdFlags binds every option to a; -t and the shortcuts append to
// one list, keeping their order.
func defineOdFlags(fs *flag.FlagSet, a *odArgs) {
	addType := func(t string) error { a.types = append(a.types, t); return nil }
	for _, n := range []string{"t", "format"} {
		fs.Func(n, "output format TYPE: a, c, d[SIZE], u[SIZE], o[SIZE], x[SIZE], z suffix", addType)
	}
	for letter, t := range odShortcutTypes {
		fs.BoolFunc(letter, "same as -t "+t, func(string) error { return addType(t) })
	}
	stringFlag(fs, &a.radix, "offset radix: d, o, x or n (none)", "A", "address-radix")
	stringFlag(fs, &a.skip, "skip SKIP bytes of input first", "j", "skip-bytes")
	stringFlag(fs, &a.limit, "dump at most COUNT bytes", "N", "read-bytes")
	stringFlag(fs, &a.width, "BYTES per output line (-w alone: 32)", "w", "width")
	boolFlag(fs, &a.verbose, "do not abbreviate repeated lines with *", "v", "output-duplicates")
}

// buildOdOptions checks the typed options and turns them into odOptions.
func buildOdOptions(a odArgs, files []string) (odOptions, error) {
	o := odOptions{files: files, verbose: a.verbose, limit: -1}
	addr, err := parseRadix(a.radix)
	if err != nil {
		return o, err
	}
	o.addr = addr
	if len(a.types) == 0 {
		a.types = []string{defaultODType}
	}
	for _, t := range a.types {
		specs, err := parseTypes(t)
		if err != nil {
			return o, err
		}
		o.specs = append(o.specs, specs...)
	}
	return o, parseOdNumbers(a, &o)
}

// parseOdNumbers reads -j, -N and -w.
func parseOdNumbers(a odArgs, o *odOptions) error {
	var err error
	if o.skip, err = sizeArgument('j', a.skip); err != nil {
		return err
	}
	if a.limit != "" {
		n, err := sizeArgument('N', a.limit)
		if err != nil {
			return err
		}
		o.limit = int64(n) // #nosec G115 -- sizeArgument refuses values above math.MaxInt64
	}
	if a.width != "" {
		o.width, err = strconv.Atoi(a.width)
		if err != nil || o.width <= 0 || o.width > maxODWidth {
			return badOdArgument('w', a.width)
		}
		o.widthSet = true
	}
	return nil
}

// sizeArgument reads -j's or -N's value ("" is 0), at most MaxInt64.
func sizeArgument(option byte, value string) (uint64, error) {
	if value == "" {
		return 0, nil
	}
	n, err := parseSize(value)
	if err != nil || n > math.MaxInt64 {
		return 0, badOdArgument(option, value)
	}
	return n, nil
}

// parseRadix reads -A.
func parseRadix(r string) (addressFormat, error) {
	switch r {
	case "o":
		return addressFormat{base: 8, width: 7}, nil
	case "d":
		return addressFormat{base: 10, width: 7}, nil
	case "x":
		return addressFormat{base: 16, width: 6}, nil
	case "n":
		return addressFormat{}, nil
	}
	return addressFormat{}, badRadix(r)
}

// layoutOd settles the bytes per line and each type's padding; it returns
// GNU's warning when -w had to be changed.
func layoutOd(o *odOptions) string {
	warning := settleWidth(o)
	spreadFields(o.specs, o.width)
	return warning
}

// settleWidth makes the bytes per line a multiple of every type's size:
// 16 by default, -w's value when it is one, the least common multiple
// (with a warning) when it is not.
func settleWidth(o *odOptions) string {
	unit := 1
	for _, s := range o.specs {
		unit = lcm(unit, s.size)
	}
	switch {
	case !o.widthSet:
		o.width = unit * max(1, defaultODWidth/unit)
	case o.width%unit != 0:
		warning := "warning: invalid width " + strconv.Itoa(o.width) + "; using " + strconv.Itoa(unit) + " instead"
		o.width = unit
		return warning
	}
	return ""
}

// spreadFields gives every type the padding that stretches its line to
// the widest type's, so the columns of all the types line up as GNU's do.
func spreadFields(specs []odSpec, width int) {
	widest := 0
	for _, s := range specs {
		widest = max(widest, (s.width+1)*(width/s.size))
	}
	for i := range specs {
		specs[i].pad = widest - specs[i].width*(width/specs[i].size)
	}
}
