package lines

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const expandUsage = "expand [-i] [-t N | -t LIST] [file]..."

// defaultTabStops are every 8 columns.
var defaultTabStops = tabStops{every: 8}

// expandTool turns tabs into spaces.
type expandTool struct{}

// Run is expand.
func (expandTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "expand")
	fs := getopt.NewFlagSet("expand", expandUsage, env.Stderr)
	e := &expander{out: s.out}
	var tabs string
	boolFlag(fs, &e.initial, "i", "initial", "do not convert tabs after non-blanks")
	stringFlag(fs, &tabs, "t", "tabs", "", "tab stops: every N columns, or a list")
	files, err := getopt.Parse(fs, rewriteObsoleteCount(args, "t"), "i", "t")
	if err == nil {
		e.stops, err = tabsOption(tabs)
	}
	if err != nil {
		return s.argStatus(err)
	}
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		e.col, e.nonBlank = 0, false
		return eachUnit(r, false, e.add)
	}))
}

// tabsOption is -t's stops, every 8 columns when it was not given.
func tabsOption(text string) (tabStops, error) {
	if text == "" {
		return defaultTabStops, nil
	}
	t, err := parseTabStops(text)
	if err != nil {
		return tabStops{}, invalidValueError{what: "invalid tab size", value: text, class: ErrInvalidTabStops}
	}
	return t, nil
}

// add writes one character, a tab as spaces to the next stop (with -i
// only while the line has had nothing but blanks).
func (e *expander) add(unit []byte, r rune) error {
	switch {
	case r == '\t' && (!e.initial || !e.nonBlank):
		e.tab()
	case r == '\n':
		_ = e.out.WriteByte('\n')
		e.col, e.nonBlank = 0, false
	case r == '\b':
		_ = e.out.WriteByte('\b')
		e.col = max(e.col-1, 0)
	default:
		_, _ = e.out.Write(unit)
		e.col++
		e.nonBlank = e.nonBlank || !isBlank(r)
	}
	return writeErr(e.out)
}

// tab writes spaces to the next stop; past a list's last stop, one space.
func (e *expander) tab() {
	next, ok := e.stops.next(e.col)
	if !ok {
		next = e.col + 1
	}
	_ = writeSpaces(e.out, next-e.col)
	e.col = next
}
