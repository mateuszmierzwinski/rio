package fields

import (
	"bufio"
	"context"
	"fmt"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const commUsage = "comm [OPTION]... FILE1 FILE2"

// commTool is comm: it compares two sorted files line by line, in three
// columns: lines only in FILE1, only in FILE2, and in both.
type commTool struct{}

// outOfOrder is whether line sorts before the previous one, the first
// time it happens (each input is reported once).
func (c *orderChecker) outOfOrder(line string, fold bool) bool {
	bad := c.have && !c.reported && compareKeysFold(c.prev, line, fold) > 0
	c.prev, c.have = line, true
	if bad {
		c.reported = true
	}
	return bad
}

// Run merges the two inputs, streaming; an input out of order is reported
// and makes the status 1.
func (commTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, files, err := parseCommArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	set, err := openSources(env, files, '\n')
	if err != nil {
		return reportErr(env, "comm", err)
	}
	defer set.close()
	run := &commRun{o: o, env: env, w: bufio.NewWriter(env.Stdout)}
	run.src[1], run.src[2] = set.sources[0], set.sources[1]
	err = run.merge(ctx)
	_ = run.w.Flush()
	if err != nil {
		return reportErr(env, "comm", err)
	}
	if run.unsorted {
		return coreutils.Report(env, "comm", errUnsorted)
	}
	return 0
}

// parseCommArgs reads comm's options and its two operands.
func parseCommArgs(env *coreutils.Env, args []string) (commOptions, []string, error) {
	fs := getopt.NewFlagSet("comm", commUsage, env.Stderr)
	o := commOptions{checkOrder: true}
	var noCheck bool
	for col := 1; col <= 3; col++ {
		fs.BoolVar(&o.hide[col], fmt.Sprint(col), false, fmt.Sprintf("suppress column %d", col))
	}
	delim := optString{val: "\t"}
	varOption(fs, &delim, "separate columns with STR", "output-delimiter")
	boolOption(fs, &noCheck, "do not check that the input is correctly sorted", "nocheck-order")
	files, err := getopt.Parse(fs, args, "123", "")
	if err != nil {
		return o, nil, err
	}
	o.delim, o.checkOrder = delim.val, !noCheck
	if err := twoOperands(files); err != nil {
		usageError(env, "comm", err)
		return o, nil, getopt.ErrUsage
	}
	return o, files, nil
}

// twoOperands checks for exactly two file operands.
func twoOperands(files []string) error {
	switch {
	case len(files) == 0:
		return operandError{}
	case len(files) == 1:
		return operandError{operand: files[0]}
	case len(files) > 2:
		return operandError{extra: true, operand: files[2]}
	}
	return nil
}

// merge walks both inputs together, writing each line in its column.
func (r *commRun) merge(ctx context.Context) error {
	for _, i := range []int{1, 2} {
		if err := r.advance(ctx, i); err != nil {
			return err
		}
	}
	for r.ok[1] || r.ok[2] {
		col := r.column()
		r.write(col)
		for _, i := range advancedBy(col) {
			if err := r.advance(ctx, i); err != nil {
				return err
			}
		}
	}
	return nil
}

// column is where the current lines go: 1 or 2 for the input whose line
// sorts first, 3 when they are equal.
func (r *commRun) column() int {
	switch {
	case !r.ok[2]:
		return 1
	case !r.ok[1]:
		return 2
	}
	switch d := strings.Compare(r.line[1], r.line[2]); {
	case d < 0:
		return 1
	case d > 0:
		return 2
	}
	return 3
}

// advancedBy is which inputs move on after a line went to column col.
func advancedBy(col int) []int {
	if col == 3 {
		return []int{1, 2}
	}
	return []int{col}
}

// advance reads input i's next line, checking its order.
func (r *commRun) advance(ctx context.Context, i int) error {
	line, ok, err := r.src[i].next(ctx)
	if err != nil {
		return err
	}
	r.line[i], r.ok[i] = line, ok
	if ok && r.o.checkOrder && r.order[i].outOfOrder(line, false) {
		r.unsorted = true
		_, _ = fmt.Fprintf(r.env.Stderr, "comm: file %d is not in sorted order\n", i)
	}
	return nil
}

// write prints the current line in column col, after the delimiters of the
// columns before it that are shown.
func (r *commRun) write(col int) {
	if r.o.hide[col] {
		return
	}
	for c := 1; c < col; c++ {
		if !r.o.hide[c] {
			_, _ = r.w.WriteString(r.o.delim)
		}
	}
	line := r.line[1]
	if col == 2 {
		line = r.line[2]
	}
	writeRecord(r.w, line, '\n')
}
