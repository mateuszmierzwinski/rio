package fileinfo

import (
	"context"
	"flag"
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// ls's usage, its no-value letters and its default line width.
const (
	lsUsage      = "ls [-1aACbdFgHhiLlmNnopqRrSstUvXx] [-w COLS] [--color=WHEN] [--time-style=STYLE] [file...]"
	lsBools      = "1aACbdFgHhiLlmNnopqRrSstUvXx"
	defaultWidth = 80
)

// lsColors are the values --color takes; ls never colours, whichever is given.
var lsColors = map[string]bool{
	"never": true, "no": true, "none": true, "auto": true, "tty": true, "if-tty": true,
	"always": true, "yes": true, "force": true,
}

// lsTool lists directories, as GNU ls: the formats -l, -1, -C, -x and -m,
// the sort keys, -R, and the long format's owner names and dates.
type lsTool struct{}

// Run lists each operand ("." when none): files first, then directories.
func (lsTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseLsArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	return newLsRun(ctx, env, o).run(operands)
}

// parseLsArgs reads ls's options; where several set one thing (the
// format, the sort key, -a/-A, -F/-p, -q/-b/-N) the last one wins.
func parseLsArgs(env *coreutils.Env, args []string) (lsOptions, []string, error) {
	o := defaultLsOptions(env)
	fs := getopt.NewFlagSet("ls", lsUsage, env.Stderr)
	var style, color string
	var colorSet bool
	bindLsFormat(fs, &o)
	bindLsSort(fs, &o)
	bindLsShow(fs, &o)
	bindLsFields(fs, &o)
	fs.StringVar(&style, "time-style", "", "date format: full-iso, long-iso, iso, locale or +FORMAT")
	fs.Var(optionalFlag{dst: &color, set: &colorSet, bare: "always"}, "color", "never, auto or always (never coloured)")
	fs.IntVar(&o.width, "w", o.width, "line width")
	fs.IntVar(&o.width, "width", o.width, "line width")
	operands, err := getopt.Parse(fs, args, lsBools, "w")
	if err != nil {
		return o, nil, err
	}
	if colorSet && !lsColors[color] {
		return o, nil, usageError(env, "ls", fmt.Sprintf("%v %s for '--color'", errInvalidArgument, coreutils.QuoteAlways(color)))
	}
	return o, operands, finishLsOptions(env, &o, style)
}

// defaultLsOptions is ls before its options: columns and '?' for control
// characters on a terminal, one name a line and names as they are
// otherwise; the width from COLUMNS, or 80.
func defaultLsOptions(env *coreutils.Env) lsOptions {
	o := lsOptions{format: fmtOne, quoting: quoteLiteral, width: parseWidth(coreutils.Getenv(env, "COLUMNS"))}
	if _, err := env.Sys.TTYName(); err == nil {
		o.format, o.quoting = fmtColumns, quoteHide
	}
	if o.width == 0 {
		o.width = defaultWidth
	}
	return o
}

// finishLsOptions settles what depends on several options: the time
// style (--full-time's full-iso unless one was named), a sane width, and
// whether operand links are followed (GNU: unless -l, -d or -F).
func finishLsOptions(env *coreutils.Env, o *lsOptions, style string) error {
	if o.fullTime && style == "" {
		style = "full-iso"
	}
	st, err := parseTimeStyle(style)
	if err != nil {
		return usageError(env, "ls", fmt.Sprintf("%v %s for '--time-style'", errInvalidArgument, coreutils.QuoteAlways(style)))
	}
	o.style = st
	if o.width <= 0 {
		o.width = defaultWidth
	}
	o.derefCmdline = o.derefCmdline || o.derefAll ||
		(o.format != fmtLong && !o.dirsAsFiles && o.indicator != indicatorClassify)
	return nil
}

// bindLsFormat binds the format options: -l and its kin -n, -g, -o and
// --full-time, then -1, -C, -x and -m.
func bindLsFormat(fs *flag.FlagSet, o *lsOptions) {
	fs.Var(choiceFlag{dst: &o.format, val: fmtLong}, "l", "long listing")
	fs.Var(choiceFlag{dst: &o.format, val: fmtLong, also: &o.numeric}, "n", "long listing, numeric owners")
	fs.Var(choiceFlag{dst: &o.format, val: fmtLong, also: &o.numeric}, "numeric-uid-gid", "as -n")
	fs.Var(choiceFlag{dst: &o.format, val: fmtLong, also: &o.noOwner}, "g", "long listing without the owner")
	fs.Var(choiceFlag{dst: &o.format, val: fmtLong, also: &o.noGroup}, "o", "long listing without the group")
	fs.Var(choiceFlag{dst: &o.format, val: fmtLong, also: &o.fullTime}, "full-time", "long listing, full-iso dates")
	fs.Var(choiceFlag{dst: &o.format, val: fmtOne}, "1", "one name a line")
	fs.Var(choiceFlag{dst: &o.format, val: fmtColumns}, "C", "columns, down")
	fs.Var(choiceFlag{dst: &o.format, val: fmtAcross}, "x", "columns, across")
	fs.Var(choiceFlag{dst: &o.format, val: fmtCommas}, "m", "names separated by commas")
}

// bindLsSort binds the sort keys -t, -S, -X, -v and -U, -r and
// --group-directories-first.
func bindLsSort(fs *flag.FlagSet, o *lsOptions) {
	fs.Var(choiceFlag{dst: &o.sortBy, val: sortTime}, "t", "newest first")
	fs.Var(choiceFlag{dst: &o.sortBy, val: sortSize}, "S", "largest first")
	fs.Var(choiceFlag{dst: &o.sortBy, val: sortExt}, "X", "by extension")
	fs.Var(choiceFlag{dst: &o.sortBy, val: sortVersion}, "v", "natural sort of version numbers")
	fs.Var(choiceFlag{dst: &o.sortBy, val: sortNone}, "U", "directory order")
	fs.BoolVar(&o.reverse, "r", false, "reverse the order")
	fs.BoolVar(&o.reverse, "reverse", false, "as -r")
	fs.BoolVar(&o.groupDirsFirst, "group-directories-first", false, "directories before files")
}

// bindLsShow binds what is listed and how names look: -a, -A, -d, -R, -L,
// -H, -F, -p, -q, -b and -N.
func bindLsShow(fs *flag.FlagSet, o *lsOptions) {
	fs.Var(choiceFlag{dst: &o.show, val: showAll}, "a", "include . and dot files")
	fs.Var(choiceFlag{dst: &o.show, val: showAll}, "all", "as -a")
	fs.Var(choiceFlag{dst: &o.show, val: showAlmostAll}, "A", "include dot files, not . and ..")
	fs.Var(choiceFlag{dst: &o.show, val: showAlmostAll}, "almost-all", "as -A")
	fs.BoolVar(&o.dirsAsFiles, "d", false, "list directories themselves")
	fs.BoolVar(&o.dirsAsFiles, "directory", false, "as -d")
	fs.BoolVar(&o.recursive, "R", false, "list subdirectories recursively")
	fs.BoolVar(&o.recursive, "recursive", false, "as -R")
	fs.BoolVar(&o.derefAll, "L", false, "follow every link")
	fs.BoolVar(&o.derefAll, "dereference", false, "as -L")
	fs.BoolVar(&o.derefCmdline, "H", false, "follow links named as operands")
	fs.Var(choiceFlag{dst: &o.indicator, val: indicatorClassify}, "F", "append / * @ | =")
	fs.Var(choiceFlag{dst: &o.indicator, val: indicatorClassify}, "classify", "as -F")
	fs.Var(choiceFlag{dst: &o.indicator, val: indicatorSlash}, "p", "append / to directories")
	fs.Var(choiceFlag{dst: &o.quoting, val: quoteHide}, "q", "control characters as ?")
	fs.Var(choiceFlag{dst: &o.quoting, val: quoteEscape}, "b", "control characters as C escapes")
	fs.Var(choiceFlag{dst: &o.quoting, val: quoteLiteral}, "N", "names as they are")
}

// bindLsFields binds the extra fields and units: -i, -s and -h.
func bindLsFields(fs *flag.FlagSet, o *lsOptions) {
	fs.BoolVar(&o.inode, "i", false, "print inode numbers")
	fs.BoolVar(&o.inode, "inode", false, "as -i")
	fs.BoolVar(&o.blocks, "s", false, "print allocated size in 1K blocks")
	fs.BoolVar(&o.blocks, "size", false, "as -s")
	fs.BoolVar(&o.human, "h", false, "sizes as 1K, 234M, 2G")
	fs.BoolVar(&o.human, "human-readable", false, "as -h")
}
