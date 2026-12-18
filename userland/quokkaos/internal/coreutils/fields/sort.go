package fields

import (
	"context"
	"flag"
	"fmt"
	"io"
	"slices"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	sortUsage = "sort [OPTION]... [FILE]..."
	// sortCannotRead is how sort words an input it cannot read, before the name.
	sortCannotRead = "sort: cannot read"
	// sortOpenFailed is how sort words an output file it cannot open.
	sortOpenFailed = "sort: open failed"
	// sortFailure is sort's status for every error, usage or not, as GNU's.
	sortFailure = 2
)

// sortOrderNames are the GNU long name and the usage of each ordering letter.
var sortOrderNames = map[byte][2]string{
	'b': {"ignore-leading-blanks", "ignore leading blanks"},
	'd': {"dictionary-order", "consider only blanks and alphanumeric characters"},
	'f': {"ignore-case", "fold lower case to upper case characters"},
	'g': {"general-numeric-sort", "compare according to general numerical value"},
	'h': {"human-numeric-sort", "compare human readable numbers (e.g., 2K 1G)"},
	'i': {"ignore-nonprinting", "consider only printable characters"},
	'M': {"month-sort", "compare (unknown) < 'JAN' < ... < 'DEC'"},
	'n': {"numeric-sort", "compare according to string numerical value"},
	'r': {"reverse", "reverse the result of comparisons"},
	'V': {"version-sort", "natural sort of (version) numbers within text"},
}

// sortTool is sort: it writes the sorted concatenation of its inputs, or
// with -c/-C checks that one input is sorted already.
type sortTool struct{}

// Run sorts. Every error is status 2, as GNU's; a -c disorder is status 1.
func (sortTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, files, err := parseSortArgs(env, args)
	if err != nil {
		return sortFailure
	}
	if o.check != checkNone {
		return runSortCheck(ctx, env, o, files)
	}
	lines, status := readAllRecords(ctx, env, sortCannotRead, files, o.delim)
	if status != 0 {
		return sortFailure
	}
	s := newSorter(o)
	slices.SortStableFunc(lines, s.compare)
	if o.unique {
		lines = slices.CompactFunc(lines, func(a, b string) bool { return s.compare(a, b) == 0 })
	}
	if err := withOutput(env, o.output, writeAll(lines, o.delim)); err != nil {
		reportErr(env, sortOpenFailed, err)
		return sortFailure
	}
	return 0
}

// parseSortArgs reads sort's options and operands; a bad one is reported
// and returned as getopt.ErrUsage.
func parseSortArgs(env *coreutils.Env, args []string) (sortOptions, []string, error) {
	fs := getopt.NewFlagSet("sort", sortUsage, env.Stderr)
	f := defineSortFlags(fs)
	files, err := getopt.Parse(fs, args, "nrufbdihgVMscCz", "kot")
	if err != nil {
		return sortOptions{}, nil, err
	}
	o, err := f.options()
	if err == nil && o.check != checkNone && len(files) > 1 {
		err = checkExtraError(files[1])
	}
	if err != nil {
		coreutils.Report(env, "sort", err)
		return sortOptions{}, nil, getopt.ErrUsage
	}
	return o, files, nil
}

// defineSortFlags defines sort's options on fs.
func defineSortFlags(fs *flag.FlagSet) *sortFlags {
	f := &sortFlags{order: map[byte]*bool{}}
	for _, c := range []byte(sortOrderLetters) {
		f.order[c] = new(bool)
		boolOption(fs, f.order[c], sortOrderNames[c][1], string(c), sortOrderNames[c][0])
	}
	boolOption(fs, &f.unique, "output only the first of an equal run", "u", "unique")
	boolOption(fs, &f.stable, "stabilize sort by disabling last-resort comparison", "s", "stable")
	boolOption(fs, &f.check, "check for sorted input; do not sort", "c", "check")
	boolOption(fs, &f.quiet, "like -c, but do not report the first bad line", "C")
	boolOption(fs, &f.zero, "line delimiter is NUL, not newline", "z", "zero-terminated")
	varOption(fs, &f.output, "write result to FILE instead of standard output", "o", "output")
	varOption(fs, &f.tab, "use SEP instead of non-blank to blank transition", "t", "field-separator")
	varOption(fs, &f.keys, "sort via a key; KEYDEF gives location and type", "k", "key")
	return f
}

// options checks and combines the options as read.
func (f *sortFlags) options() (sortOptions, error) {
	global, err := flagsFromLetters(f.orderLetters())
	if err != nil {
		return sortOptions{}, err
	}
	tab, err := parseTab(f.tab)
	if err != nil {
		return sortOptions{}, err
	}
	keys, err := parseKeys(f.keys, global)
	if err != nil {
		return sortOptions{}, err
	}
	o := sortOptions{global: global, keys: keys, unique: f.unique, stable: f.stable, output: f.output.val,
		tab: tab, delim: recordDelim(f.zero), check: checkModeOf(f.check, f.quiet)}
	return o, nil
}

// orderLetters are the ordering letters given as options, in a fixed order.
func (f *sortFlags) orderLetters() string {
	var b []byte
	for _, c := range []byte(sortOrderLetters) {
		if *f.order[c] {
			b = append(b, c)
		}
	}
	return string(b)
}

// parseKeys reads each -k; a key with no ordering letters of its own takes
// the global ones, as GNU's does.
func parseKeys(specs []string, global keyFlags) ([]sortKey, error) {
	keys := make([]sortKey, 0, len(specs))
	for _, spec := range specs {
		k, err := parseKeySpec(spec)
		if err != nil {
			return nil, err
		}
		if k.flags == (keyFlags{}) {
			k.flags = global
		}
		keys = append(keys, k)
	}
	return keys, nil
}

// checkModeOf is the check -c and -C ask for; -C wins.
func checkModeOf(check, quiet bool) checkMode {
	switch {
	case quiet:
		return checkQuiet
	case check:
		return checkLoud
	}
	return checkNone
}

// recordDelim is the record delimiter: NUL with -z, else newline.
func recordDelim(zero bool) byte {
	if zero {
		return 0
	}
	return '\n'
}

// runSortCheck is -c and -C: status 1 at the first line out of order
// (which -c reports), 0 when the input is sorted.
func runSortCheck(ctx context.Context, env *coreutils.Env, o sortOptions, files []string) int {
	s := newSorter(o)
	disorder := false
	status := coreutils.ForEachInput(env, sortCannotRead, files, func(r io.Reader, name string) error {
		var err error
		disorder, err = findDisorder(ctx, env, s, newRecordSource(r, name, o.delim))
		return err
	})
	switch {
	case status != 0:
		return sortFailure
	case disorder:
		return 1
	}
	return 0
}

// findDisorder reads src until a record is out of order, reporting it
// unless -C asked for quiet.
func findDisorder(ctx context.Context, env *coreutils.Env, s sorter, src *recordSource) (bool, error) {
	prev, have := "", false
	for {
		rec, ok, err := src.next(ctx)
		if err != nil || !ok {
			return false, err
		}
		if have && s.outOfOrder(prev, rec) {
			if s.o.check == checkLoud {
				_, _ = fmt.Fprintf(env.Stderr, "sort: %s:%d: disorder: %s\n", coreutils.Quote(src.name), src.count,
					coreutils.Printable(rec))
			}
			return true, nil
		}
		prev, have = rec, true
	}
}
