package fileops

import (
	"context"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const touchUsage = "touch [-acm] [-d DATE] [-t STAMP] [-r FILE] FILE..."

// touchTool sets files' times, creating them when missing, as GNU touch.
type touchTool struct{}

// Run touches each operand.
func (touchTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseTouch(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	times, status := touchTimesFor(env, o)
	if status != 0 {
		return status
	}
	if len(operands) == 0 {
		return usageFail(env, "touch", "missing file operand")
	}
	for _, p := range operands {
		status |= touchOne(env, o, times, p)
	}
	return status
}

// parseTouch reads touch's options.
func parseTouch(env *coreutils.Env, args []string) (touchOptions, []string, error) {
	var o touchOptions
	fs := getopt.NewFlagSet("touch", touchUsage, env.Stderr)
	fs.BoolVar(&o.atimeOnly, "a", false, "change only the access time")
	fs.BoolVar(&o.mtimeOnly, "m", false, "change only the modification time")
	fs.BoolVar(&o.noCreate, "c", false, "do not create any files")
	fs.BoolVar(&o.noCreate, "no-create", false, "same as -c")
	fs.StringVar(&o.date, "d", "", "use DATE (@epoch, YYYY-MM-DD[ HH:MM[:SS]], now)")
	fs.StringVar(&o.date, "date", "", "same as -d")
	fs.StringVar(&o.stamp, "t", "", "use [[CC]YY]MMDDhhmm[.ss]")
	fs.StringVar(&o.ref, "r", "", "use this file's times")
	fs.StringVar(&o.ref, "reference", "", "same as -r")
	operands, err := getopt.Parse(fs, args, "amc", "dtr")
	return o, operands, err
}

// touchTimesFor is the times to set: now, a reference file's, -d's or
// -t's; and which of the two, from -a and -m.
func touchTimesFor(env *coreutils.Env, o touchOptions) (touchTimes, int) {
	now := env.Sys.Now()
	t := touchTimes{atime: now, mtime: now, setA: o.atimeOnly || !o.mtimeOnly, setM: o.mtimeOnly || !o.atimeOnly}
	if o.ref != "" {
		fi, err := env.FS.Stat(o.ref)
		if err != nil {
			return t, fail(env, "touch", "failed to get attributes of", o.ref, err)
		}
		t.atime, t.mtime = coreutils.MetaOf(fi).Atime, fi.ModTime()
	}
	text, parse := o.date, parseTouchDate
	if o.stamp != "" {
		text, parse = o.stamp, parseTouchStamp
	}
	if text == "" {
		return t, 0
	}
	at, err := parse(text, now)
	if err != nil {
		return t, failPlain(env, "touch", "invalid date format "+coreutils.QuoteAlways(text))
	}
	t.atime, t.mtime = at, at
	return t, 0
}

// touchOne creates p when it is missing (unless -c), then sets its times;
// a time not being set keeps its current value. "-" is standard output,
// which has no times to set here.
func touchOne(env *coreutils.Env, o touchOptions, t touchTimes, p string) int {
	if p == coreutils.Stdin {
		return 0
	}
	if status, done := createMissing(env, o, p); done {
		return status
	}
	fi, err := env.FS.Stat(p)
	if err != nil {
		return fail(env, "touch", "cannot touch", p, err)
	}
	atime, mtime := coreutils.MetaOf(fi).Atime, fi.ModTime()
	if t.setA {
		atime = t.atime
	}
	if t.setM {
		mtime = t.mtime
	}
	if err := env.FS.Chtimes(p, atime, mtime); err != nil {
		return fail(env, "touch", "setting times of", p, err)
	}
	return 0
}

// createMissing makes p as an empty file when it does not exist; done is
// set when touch has nothing more to do with p (-c, or a failure).
func createMissing(env *coreutils.Env, o touchOptions, p string) (int, bool) {
	if _, err := env.FS.Stat(p); err == nil {
		return 0, false
	}
	if o.noCreate {
		return 0, true
	}
	f, err := env.FS.OpenFile(p, os.O_WRONLY|os.O_CREATE, 0o666)
	if err != nil {
		return fail(env, "touch", "cannot touch", p, err), true
	}
	_ = f.Close()
	return 0, false
}
