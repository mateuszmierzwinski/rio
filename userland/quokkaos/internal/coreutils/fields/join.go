package fields

import (
	"bufio"
	"context"
	"flag"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const joinUsage = "join [OPTION]... FILE1 FILE2"

// joinTool is join: for each pair of lines of two sorted files with the
// same join field, it writes one line joining them.
type joinTool struct{}

// Run joins, holding no more than one group of equal keys per input.
func (joinTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, files, err := parseJoinArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	set, err := openSources(env, files, '\n')
	if err != nil {
		return reportErr(env, "join", err)
	}
	defer set.close()
	r := &joinRun{o: o, env: env, w: bufio.NewWriter(env.Stdout)}
	for i := 1; i <= 2; i++ {
		r.side[i] = &joinSide{src: set.sources[i-1], field: o.field[i]}
	}
	err = r.merge(ctx)
	_ = r.w.Flush()
	if err != nil {
		return reportErr(env, "join", err)
	}
	if r.unsorted {
		return coreutils.Report(env, "join", errUnsorted)
	}
	return 0
}

// parseJoinArgs reads join's options and its two operands; a usage error
// is status 2, a bad value status 1, as GNU's.
func parseJoinArgs(env *coreutils.Env, args []string) (joinOptions, []string, error) {
	fs := getopt.NewFlagSet("join", joinUsage, env.Stderr)
	f := defineJoinFlags(fs)
	files, err := getopt.Parse(fs, args, "i", "12jtaveo")
	if err == nil {
		err = twoOperands(files)
	}
	if err != nil {
		if err != getopt.ErrUsage {
			usageError(env, "join", err)
		}
		return joinOptions{}, nil, getopt.ErrUsage
	}
	o, err := f.options()
	if err != nil {
		reportErr(env, "join", err)
		return joinOptions{}, nil, err
	}
	return o, files, nil
}

// defineJoinFlags defines join's options on fs.
func defineJoinFlags(fs *flag.FlagSet) *joinFlags {
	f := &joinFlags{}
	varOption(fs, &f.field1, "join on this FIELD of file 1", "1")
	varOption(fs, &f.field2, "join on this FIELD of file 2", "2")
	varOption(fs, &f.both, "equivalent to '-1 FIELD -2 FIELD'", "j")
	varOption(fs, &f.tab, "use CHAR as input and output field separator", "t")
	varOption(fs, &f.format, "obey FORMAT while constructing output line", "o")
	varOption(fs, &f.all, "also print unpairable lines from file FILENUM", "a")
	varOption(fs, &f.only, "like -a FILENUM, but suppress joined output lines", "v")
	fs.StringVar(&f.empty, "e", "", "replace missing input fields with EMPTY")
	boolOption(fs, &f.ignoreCase, "ignore differences in case when comparing fields", "i", "ignore-case")
	boolOption(fs, &f.noCheck, "do not check that the input is correctly sorted", "nocheck-order")
	return f
}

// options checks the options as read.
func (f *joinFlags) options() (joinOptions, error) {
	o := joinOptions{field: [3]int{0, 1, 1}, empty: f.empty, ignoreCase: f.ignoreCase, checkOrder: !f.noCheck,
		onlyUnpair: len(f.only) > 0}
	if err := f.fieldNumbers(&o); err != nil {
		return o, err
	}
	if err := f.fileNumbers(&o); err != nil {
		return o, err
	}
	if len(f.tab.val) > 1 {
		return o, multiTabError(f.tab.val)
	}
	o.tab = f.tab.val
	if f.format.set {
		var err error
		if o.format, err = parseJoinFormat(f.format.val); err != nil {
			return o, err
		}
	}
	return o, nil
}

// fieldNumbers reads -j, -1 and -2 into o.field.
func (f *joinFlags) fieldNumbers(o *joinOptions) error {
	for _, c := range []fieldChoice{{&f.both, 1}, {&f.both, 2}, {&f.field1, 1}, {&f.field2, 2}} {
		if !c.opt.set {
			continue
		}
		n, err := parseCount(c.opt.val, "field number")
		if err != nil {
			return err
		}
		o.field[c.file] = int(n)
	}
	return nil
}

// fileNumbers reads -a and -v, each naming file 1 or 2.
func (f *joinFlags) fileNumbers(o *joinOptions) error {
	for _, v := range append(append([]string(nil), f.all...), f.only...) {
		if v != "1" && v != "2" {
			return invalidValueError{"file number", v}
		}
		o.unpaired[v[0]-'0'] = true
	}
	return nil
}

// merge walks both inputs a group of equal keys at a time.
func (r *joinRun) merge(ctx context.Context) error {
	for i := 1; i <= 2; i++ {
		if err := r.refill(ctx, i); err != nil {
			return err
		}
	}
	for len(r.group[1]) > 0 || len(r.group[2]) > 0 {
		col := r.groupColumn()
		if col == 3 {
			r.writePairs()
		} else {
			r.writeUnpaired(col)
		}
		for _, i := range advancedBy(col) {
			if err := r.refill(ctx, i); err != nil {
				return err
			}
		}
	}
	return nil
}

// groupColumn is 1 or 2 for the input whose group's key sorts first (an
// unpaired group), 3 when the keys pair.
func (r *joinRun) groupColumn() int {
	switch {
	case len(r.group[2]) == 0:
		return 1
	case len(r.group[1]) == 0:
		return 2
	}
	switch d := compareKeysFold(r.group[1][0].key, r.group[2][0].key, r.o.ignoreCase); {
	case d < 0:
		return 1
	case d > 0:
		return 2
	}
	return 3
}

// refill reads input i's next group: the line read ahead and every line
// after it with an equal key.
func (r *joinRun) refill(ctx context.Context, i int) error {
	s := r.side[i]
	r.group[i] = r.group[i][:0]
	if !s.hasAhead {
		if err := r.readAhead(ctx, i); err != nil || !s.hasAhead {
			return err
		}
	}
	for s.hasAhead && (len(r.group[i]) == 0 || compareKeysFold(s.ahead.key, r.group[i][0].key, r.o.ignoreCase) == 0) {
		r.group[i] = append(r.group[i], s.ahead)
		if err := r.readAhead(ctx, i); err != nil {
			return err
		}
	}
	return nil
}

// readAhead reads input i's next line into its look-ahead, checking order.
func (r *joinRun) readAhead(ctx context.Context, i int) error {
	s := r.side[i]
	rec, ok, err := s.src.next(ctx)
	if err != nil {
		return err
	}
	s.hasAhead = ok
	if !ok {
		return nil
	}
	fields := splitJoinFields(rec, r.o.tab)
	s.ahead = joinLine{fields: fields, key: fieldAt(fields, s.field)}
	if r.o.checkOrder && s.order.outOfOrder(s.ahead.key, r.o.ignoreCase) {
		r.unsorted = true
		_, _ = fmt.Fprintf(r.env.Stderr, "join: %v\n",
			unsortedFileError{coreutils.Quote(s.src.name), s.src.count, coreutils.Printable(rec)})
	}
	return nil
}

// fieldAt is fields' n-th (from 1), "" when the line has fewer.
func fieldAt(fields []string, n int) string {
	if n < 1 || n > len(fields) {
		return ""
	}
	return fields[n-1]
}

// writePairs writes every pairing of the two groups, unless -v.
func (r *joinRun) writePairs() {
	if r.o.onlyUnpair {
		return
	}
	for i := range r.group[1] {
		for j := range r.group[2] {
			r.writeLine(&r.group[1][i], &r.group[2][j])
		}
	}
}

// writeUnpaired writes input i's group alone, when -a or -v asked for it.
func (r *joinRun) writeUnpaired(i int) {
	if !r.o.unpaired[i] {
		return
	}
	for k := range r.group[i] {
		if i == 1 {
			r.writeLine(&r.group[1][k], nil)
		} else {
			r.writeLine(nil, &r.group[2][k])
		}
	}
}

// writeLine writes one output line from a line of each input (nil for an
// unpaired side): -o's fields, or the join field and then the others.
func (r *joinRun) writeLine(a, b *joinLine) {
	var out []string
	if r.o.format != nil {
		for _, f := range r.o.format {
			out = append(out, r.formatField(f, a, b))
		}
	} else {
		out = r.defaultFields(a, b)
	}
	sep := r.o.tab
	if sep == "" {
		sep = " "
	}
	writeRecord(r.w, strings.Join(out, sep), '\n')
}

// defaultFields is join's default output: the join field, the rest of
// line a, the rest of line b.
func (r *joinRun) defaultFields(a, b *joinLine) []string {
	key := a
	if key == nil {
		key = b
	}
	out := []string{key.key}
	out = appendOtherFields(out, a, r.o.field[1])
	return appendOtherFields(out, b, r.o.field[2])
}

// appendOtherFields appends l's fields but the join field (none for nil).
func appendOtherFields(out []string, l *joinLine, field int) []string {
	if l == nil {
		return out
	}
	for i, f := range l.fields {
		if i != field-1 {
			out = append(out, f)
		}
	}
	return out
}

// formatField is one -o item's value, -e's EMPTY when the line lacks it.
func (r *joinRun) formatField(f joinField, a, b *joinLine) string {
	line := a
	if f.file == 2 || (f.file == 0 && a == nil) {
		line = b
	}
	v, ok := "", false
	switch {
	case line == nil:
	case f.file == 0:
		v, ok = line.key, true
	case f.field <= len(line.fields):
		v, ok = line.fields[f.field-1], true
	}
	if !ok {
		return r.o.empty
	}
	return v
}
