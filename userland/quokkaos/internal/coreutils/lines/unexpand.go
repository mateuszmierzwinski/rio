package lines

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const unexpandUsage = "unexpand [-a] [--first-only] [-t N | -t LIST] [file]..."

// unexpandTool turns runs of blanks that reach a tab stop into tabs: the
// leading ones, or all with -a.
type unexpandTool struct{}

// Run is unexpand.
func (unexpandTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	s := newSession(ctx, env, "unexpand")
	u, files, err := parseUnexpandArgs(env, args)
	if err != nil {
		return s.argStatus(err)
	}
	u.out = s.out
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		u.newLine()
		err := eachUnit(r, false, u.add)
		u.flush()
		return err
	}))
}

// parseUnexpandArgs reads unexpand's options: -t implies -a, unless
// --first-only says otherwise.
func parseUnexpandArgs(env *coreutils.Env, args []string) (*unexpander, []string, error) {
	fs := getopt.NewFlagSet("unexpand", unexpandUsage, env.Stderr)
	u := &unexpander{}
	var tabs string
	var firstOnly bool
	boolFlag(fs, &u.all, "a", "all", "convert all blanks, not only leading ones")
	fs.BoolVar(&firstOnly, "first-only", false, "convert only leading blanks (even with -t)")
	stringFlag(fs, &tabs, "t", "tabs", "", "tab stops: every N columns, or a list")
	files, err := getopt.Parse(fs, rewriteObsoleteCount(args, "t"), "a", "t")
	if err == nil {
		u.stops, err = tabsOption(tabs)
	}
	u.all = (u.all || tabs != "") && !firstOnly
	return u, files, err
}

// add takes one character: blanks are held while they may become a tab;
// anything else writes them out as they were first.
func (u *unexpander) add(unit []byte, r rune) error {
	switch {
	case r == '\n':
		u.flush()
		_ = u.out.WriteByte('\n')
		u.newLine()
	case isBlank(r) && u.converting:
		u.blank(unit[0])
	default:
		u.flush()
		_, _ = u.out.Write(unit)
		u.col = foldColumn(u.col, r, false)
		u.converting = u.converting && u.all
	}
	return writeErr(u.out)
}

// blank holds one blank. A lone space that ended on a stop becomes a tab
// only now that another blank follows it; a run reaching a stop becomes
// one tab; past a list's last stop, blanks are written as they are.
func (u *unexpander) blank(c byte) {
	if u.singleAtStop {
		u.pending, u.singleAtStop = u.pending[:0], false
		_ = u.out.WriteByte('\t')
	}
	next, ok := u.stops.next(u.col)
	if !ok {
		u.flush()
		_ = u.out.WriteByte(c)
		u.col++
		return
	}
	u.col++
	if c == '\t' {
		u.col = next
	}
	u.pending = append(u.pending, c)
	if u.col == next {
		u.atStop()
	}
}

// atStop is the held blanks reaching a tab stop: a tab for a run, or a
// lone space kept back until the next character decides.
func (u *unexpander) atStop() {
	if len(u.pending) == 1 && u.pending[0] == ' ' {
		u.singleAtStop = true
		return
	}
	u.pending = u.pending[:0]
	_ = u.out.WriteByte('\t')
}

// flush writes the held blanks as they were.
func (u *unexpander) flush() {
	_, _ = u.out.Write(u.pending)
	u.pending, u.singleAtStop = u.pending[:0], false
}

// newLine starts a line: column 0, converting again.
func (u *unexpander) newLine() {
	u.col, u.converting = 0, true
}
