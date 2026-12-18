package fileinfo

import (
	"context"
	"fmt"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// df's usage, letters and GNU's least column widths.
const (
	dfUsage         = "df [-aHhikPT] [file...]"
	dfBools         = "aHhikPT"
	dfSourceWidth   = 14
	dfNumberWidth   = 5
	dfPercentWidth  = 4
	dfTypeWidth     = 4
	dfKiloBlockSize = 1024
)

// dfTool reports each mounted file system's size and use: all real ones,
// or those holding the operands.
type dfTool struct{}

// Run prints the table; status 1 if a file system could not be read.
func (dfTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseDfArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	mounts, err := readMounts(env)
	if err != nil {
		return coreutils.Report(env, "df", fmt.Errorf("%w: %s", errNoMountTable, coreutils.ErrText(err)))
	}
	rows, status := dfRows(env, o, mounts, operands)
	if len(rows) == 0 {
		return max(status, coreutils.Report(env, "df", errNoFileSystem))
	}
	writeTable(env.Stdout, dfColumns(o), rows)
	return status
}

// parseDfArgs reads df's options.
func parseDfArgs(env *coreutils.Env, args []string) (dfOptions, []string, error) {
	var o dfOptions
	var kilo bool
	fs := getopt.NewFlagSet("df", dfUsage, env.Stderr)
	fs.BoolVar(&o.all, "a", false, "include pseudo and duplicate file systems")
	fs.BoolVar(&o.all, "all", false, "as -a")
	fs.BoolVar(&o.human, "h", false, "sizes in powers of 1024 (1K, 234M, 2G)")
	fs.BoolVar(&o.human, "human-readable", false, "as -h")
	fs.BoolVar(&o.si, "H", false, "sizes in powers of 1000")
	fs.BoolVar(&o.si, "si", false, "as -H")
	fs.BoolVar(&o.inodes, "i", false, "inodes rather than blocks")
	fs.BoolVar(&o.inodes, "inodes", false, "as -i")
	fs.BoolVar(&o.typeCol, "T", false, "print the file system type")
	fs.BoolVar(&o.typeCol, "print-type", false, "as -T")
	fs.BoolVar(&o.posix, "P", false, "POSIX output format")
	fs.BoolVar(&o.posix, "portability", false, "as -P")
	fs.BoolVar(&kilo, "k", false, "1K blocks (the default)")
	operands, err := getopt.Parse(fs, args, dfBools, "")
	return o, operands, err
}

// dfColumns is the table's columns for the options.
func dfColumns(o dfOptions) []dfColumn {
	cols := []dfColumn{{heading: "Filesystem", minWidth: dfSourceWidth}}
	if o.typeCol {
		cols = append(cols, dfColumn{heading: "Type", minWidth: dfTypeWidth})
	}
	size, used, avail, pct := dfHeadings(o)
	return append(cols,
		dfColumn{heading: size, minWidth: dfNumberWidth, right: true},
		dfColumn{heading: used, minWidth: dfNumberWidth, right: true},
		dfColumn{heading: avail, minWidth: dfNumberWidth, right: true},
		dfColumn{heading: pct, minWidth: dfPercentWidth, right: true},
		dfColumn{heading: "Mounted on"})
}

// dfHeadings is the four number columns' headings, as GNU words them.
func dfHeadings(o dfOptions) (string, string, string, string) {
	switch {
	case o.inodes:
		return "Inodes", "IUsed", "IFree", "IUse%"
	case o.human || o.si:
		return "Size", "Used", "Avail", pctHeading(o)
	case o.posix:
		return "1024-blocks", "Used", "Available", "Capacity"
	}
	return "1K-blocks", "Used", "Available", "Use%"
}

// pctHeading is the use column's heading: Capacity with -P, else Use%.
func pctHeading(o dfOptions) string {
	if o.posix {
		return "Capacity"
	}
	return "Use%"
}

// dfRows is a row for each operand's file system, or for each real one.
func dfRows(env *coreutils.Env, o dfOptions, mounts []mountEntry, operands []string) ([][]string, int) {
	if len(operands) == 0 {
		return mountRows(env, o, listedMounts(o, mounts))
	}
	var rows [][]string
	status := 0
	for _, op := range operands {
		row, err := operandRow(env, o, mounts, op)
		if err != nil {
			status = coreutils.ReportFile(env, "df", op, coreutils.CleanErr(err))
			continue
		}
		rows = append(rows, row)
	}
	return rows, status
}

// listedMounts is the mounts df lists without operands: with -a all of
// them, otherwise not the pseudo file systems and each source only once.
func listedMounts(o dfOptions, mounts []mountEntry) []mountEntry {
	if o.all {
		return mounts
	}
	var out []mountEntry
	seen := map[string]bool{}
	for _, m := range mounts {
		if isPseudoFS(m.fstype) || seen[m.source] {
			continue
		}
		seen[m.source] = true
		out = append(out, m)
	}
	return out
}

// mountRows is a row for each mount; one that cannot be read is reported.
func mountRows(env *coreutils.Env, o dfOptions, mounts []mountEntry) ([][]string, int) {
	var rows [][]string
	status := 0
	for _, m := range mounts {
		st, err := env.FS.Statfs(m.target)
		if err != nil {
			status = coreutils.ReportFile(env, "df", m.target, coreutils.CleanErr(err))
			continue
		}
		rows = append(rows, dfRow(o, m, st))
	}
	return rows, status
}

// operandRow is the row of the file system holding op: the mount with the
// longest mount point above op's canonical path.
func operandRow(env *coreutils.Env, o dfOptions, mounts []mountEntry, op string) ([]string, error) {
	p, err := newResolver(env.FS, canonExisting, true).canonicalize(op)
	if err != nil {
		return nil, err
	}
	m, ok := mountOf(mounts, p)
	if !ok {
		m = mountEntry{source: "-", target: "-", fstype: "-"}
	}
	st, err := env.FS.Statfs(op)
	if err != nil {
		return nil, err
	}
	return dfRow(o, m, st), nil
}

// dfRow is one file system's cells.
func dfRow(o dfOptions, m mountEntry, st coreutils.FSStats) []string {
	row := []string{m.source}
	if o.typeCol {
		row = append(row, m.fstype)
	}
	total, used, avail := dfNumbers(o, st)
	return append(row, dfAmount(o, total), dfAmount(o, used), dfAmount(o, avail), percentUsed(used, avail), m.target)
}

// dfNumbers is the size, used and available amounts: bytes, or with -i
// inodes (whose free count is also what is available).
func dfNumbers(o dfOptions, st coreutils.FSStats) (uint64, uint64, uint64) {
	if o.inodes {
		return st.Files, st.Files - min(st.FilesFree, st.Files), st.FilesFree
	}
	return st.Total, st.Total - min(st.Free, st.Total), st.Avail
}

// dfAmount is an amount as df shows it: -h's or -H's units, a plain count
// of inodes, or 1K blocks rounded up.
func dfAmount(o dfOptions, n uint64) string {
	switch {
	case o.human:
		return humanSize(n, 1024)
	case o.si:
		return humanSize(n, 1000)
	case o.inodes:
		return strconv.FormatUint(n, 10)
	}
	return strconv.FormatUint(ceilDiv(n, dfKiloBlockSize), 10)
}
