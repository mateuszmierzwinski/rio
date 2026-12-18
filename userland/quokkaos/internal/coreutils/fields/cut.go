package fields

import (
	"bufio"
	"context"
	"flag"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const cutUsage = "cut OPTION... [FILE]..."

// cutTool is cut: it prints the selected bytes, characters or fields of
// each line.
type cutTool struct{}

// Run cuts each input in turn, a line at a time.
func (cutTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, files, err := parseCutArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	w := bufio.NewWriter(env.Stdout)
	defer func() { _ = w.Flush() }()
	return coreutils.ForEachInput(env, "cut", files, func(r io.Reader, _ string) error {
		return eachRecord(ctx, r, '\n', func(line string) error {
			cutLine(w, line, o)
			return nil
		})
	})
}

// parseCutArgs reads cut's options; a bad one is reported and returned as
// getopt.ErrUsage.
func parseCutArgs(env *coreutils.Env, args []string) (cutOptions, []string, error) {
	fs := getopt.NewFlagSet("cut", cutUsage, env.Stderr)
	f := defineCutFlags(fs)
	files, err := getopt.Parse(fs, args, "sn", "bcfd")
	if err != nil {
		return cutOptions{}, nil, err
	}
	o, err := f.options()
	if err != nil {
		usageError(env, "cut", err)
		return cutOptions{}, nil, getopt.ErrUsage
	}
	return o, files, nil
}

// defineCutFlags defines cut's options on fs.
func defineCutFlags(fs *flag.FlagSet) *cutFlags {
	f := &cutFlags{}
	var ignored bool
	varOption(fs, &f.bytes, "select only these bytes", "b", "bytes")
	varOption(fs, &f.chars, "select only these characters", "c", "characters")
	varOption(fs, &f.fields, "select only these fields", "f", "fields")
	varOption(fs, &f.delim, "use DELIM instead of TAB for field delimiter", "d", "delimiter")
	varOption(fs, &f.outDelim, "use STRING as the output delimiter", "output-delimiter")
	boolOption(fs, &f.onlyDelimited, "do not print lines not containing delimiters", "s", "only-delimited")
	boolOption(fs, &f.complement, "complement the set of selected bytes, characters or fields", "complement")
	boolOption(fs, &ignored, "(ignored)", "n")
	return f
}

// options checks the options as read and builds the selection.
func (f *cutFlags) options() (cutOptions, error) {
	list, fields, err := f.chosenList()
	if err != nil {
		return cutOptions{}, err
	}
	o := cutOptions{fields: f.fields.set, delim: "\t", onlyDelimited: f.onlyDelimited,
		outDelim: f.outDelim.val, outDelimSet: f.outDelim.set}
	if err = f.checkFieldOnly(o.fields); err != nil {
		return cutOptions{}, err
	}
	if f.delim.set {
		o.delim = f.delim.val
	}
	if !o.outDelimSet {
		o.outDelim = o.delim
	}
	if o.ranges, err = parseList(list, fields); err != nil {
		return cutOptions{}, err
	}
	if f.complement {
		o.ranges = complementRanges(o.ranges)
	}
	return o, nil
}

// chosenList is the one LIST given, by -b, -c or -f, and whether it lists fields.
func (f *cutFlags) chosenList() (string, bool, error) {
	var given []listChoice
	for _, c := range []listChoice{{&f.bytes, false}, {&f.chars, false}, {&f.fields, true}} {
		if c.opt.set {
			given = append(given, c)
		}
	}
	switch len(given) {
	case 0:
		return "", false, errNoList
	case 1:
		return given[0].opt.val, given[0].fields, nil
	}
	return "", false, errOneList
}

// checkFieldOnly refuses -d and -s without -f, and a -d that is not one byte.
func (f *cutFlags) checkFieldOnly(fields bool) error {
	switch {
	case f.delim.set && !fields:
		return errDelimNotFields
	case f.onlyDelimited && !fields:
		return errSuppressNotFields
	case f.delim.set && len(f.delim.val) != 1:
		return errDelimChar
	}
	return nil
}

// cutLine writes the selected part of line and a newline.
func cutLine(w *bufio.Writer, line string, o cutOptions) {
	if !o.fields {
		cutBytes(w, line, o)
		return
	}
	fields := strings.Split(line, o.delim)
	if len(fields) == 1 {
		if !o.onlyDelimited {
			writeRecord(w, line, '\n')
		}
		return
	}
	first := true
	for i, f := range fields {
		if inRanges(o.ranges, i+1) {
			if !first {
				_, _ = w.WriteString(o.outDelim)
			}
			_, _ = w.WriteString(f)
			first = false
		}
	}
	_ = w.WriteByte('\n')
}

// cutBytes writes the selected bytes of line and a newline; with
// --output-delimiter, the delimiter separates ranges that do not touch.
func cutBytes(w *bufio.Writer, line string, o cutOptions) {
	last := -1
	for i := 0; i < len(line); i++ {
		if !inRanges(o.ranges, i+1) {
			continue
		}
		if o.outDelimSet && last >= 0 && last != i-1 {
			_, _ = w.WriteString(o.outDelim)
		}
		_ = w.WriteByte(line[i])
		last = i
	}
	_ = w.WriteByte('\n')
}
