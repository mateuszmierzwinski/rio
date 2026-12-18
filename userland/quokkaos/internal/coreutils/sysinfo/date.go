package sysinfo

import (
	"context"
	"errors"
	"flag"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/strftime"
)

const (
	dateUsage = "date [-u] [-d STRING|-r FILE|-s STRING] [-R|-I[FMT]|--rfc-3339=FMT|+FORMAT] [MMDDhhmm[[CC]YY][.ss]]"
	// defaultDateFormat is date's output with no format given.
	defaultDateFormat = "%a %b %e %H:%M:%S %Z %Y"
	// rfcEmailFormat is -R's.
	rfcEmailFormat = "%a, %d %b %Y %H:%M:%S %z"
)

// isoFormats are -I's formats, by the precision named.
var isoFormats = map[string]string{
	"date": "%Y-%m-%d", "hours": "%Y-%m-%dT%H%:z", "minutes": "%Y-%m-%dT%H:%M%:z",
	"seconds": "%Y-%m-%dT%H:%M:%S%:z", "ns": "%Y-%m-%dT%H:%M:%S,%N%:z",
}

// rfc3339Formats are --rfc-3339's formats.
var rfc3339Formats = map[string]string{
	"date": "%Y-%m-%d", "seconds": "%Y-%m-%d %H:%M:%S%:z", "ns": "%Y-%m-%d %H:%M:%S.%N%:z",
}

// Messages of date's refused combinations.
const (
	dateExclusive   = "the options to specify dates for printing are mutually exclusive"
	datePrintAndSet = "the options to print and set the time may not be used together"
	dateMultiFormat = "multiple output formats specified"
)

// dateTool prints (or sets) the date, as GNU date: +FORMAT (strftime, see
// internal/strftime), -R, -I[date|hours|minutes|seconds|ns] or
// --rfc-3339=date|seconds|ns; -u for UTC; -d STRING (see parseDateString),
// -r FILE (its modification time); -s STRING or the operand
// MMDDhhmm[[CC]YY][.ss] to set the clock, after which the new time is
// printed.
type dateTool struct{}

func (dateTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, err := parseDateArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if msg := checkDateOptions(o); msg != "" {
		return usageFail(env, "date", msg, 1)
	}
	format, msg := chooseDateFormat(o)
	if msg != "" {
		return usageFail(env, "date", msg, 1)
	}
	t, status := dateToShow(env, o)
	if status != 0 {
		return status
	}
	if o.utc {
		t = t.UTC()
	}
	return emit(env, "date", strftime.Format(t, format)+"\n")
}

// parseDateArgs reads date's options and its operands: a +FORMAT and a
// time to set.
func parseDateArgs(env *coreutils.Env, args []string) (dateOptions, error) {
	var o dateOptions
	fs := getopt.NewFlagSet("date", dateUsage, env.Stderr)
	o.bind(fs)
	operands, err := getopt.Parse(fs, normalizeISOFlag(args), "uR", "dsr")
	if err != nil {
		return o, err
	}
	o.dateGiven = flagWasSet(fs, "d", "date")
	for _, op := range operands {
		if err := o.addOperand(env, op); err != nil {
			return o, err
		}
	}
	return o, nil
}

// addOperand takes a +FORMAT or a time to set; a second of either is
// refused.
func (o *dateOptions) addOperand(env *coreutils.Env, op string) error {
	switch {
	case strings.HasPrefix(op, "+") && !o.hasFormat:
		o.format, o.hasFormat = op[1:], true
	case !strings.HasPrefix(op, "+") && o.setOperand == "":
		o.setOperand = op
	default:
		extraOperand(env, "date", op)
		return getopt.ErrUsage
	}
	return nil
}

// checkDateOptions is the combination of options date refuses, "" when
// none.
func checkDateOptions(o dateOptions) string {
	sources := countTrue(o.dateGiven, o.reference != "", o.set != "")
	switch {
	case o.setOperand != "" && sources > 0:
		return datePrintAndSet
	case o.set != "" && sources > 1:
		return datePrintAndSet
	case sources > 1:
		return dateExclusive
	}
	return ""
}

// chooseDateFormat is the output format: +FORMAT, -R, -I or --rfc-3339,
// or the default; more than one, or an unknown precision, is refused.
func chooseDateFormat(o dateOptions) (string, string) {
	if countTrue(o.hasFormat, o.rfcEmail, o.iso != "", o.rfc3339 != "") > 1 {
		return "", dateMultiFormat
	}
	switch {
	case o.hasFormat:
		return o.format, ""
	case o.rfcEmail:
		return rfcEmailFormat, ""
	case o.iso != "":
		return keywordFormat(isoFormats, o.iso, "--iso-8601")
	case o.rfc3339 != "":
		return keywordFormat(rfc3339Formats, o.rfc3339, "--rfc-3339")
	}
	return defaultDateFormat, ""
}

// keywordFormat is the format the keyword (or an unambiguous prefix of
// one) names in formats, or the message refusing it.
func keywordFormat(formats map[string]string, keyword, option string) (string, string) {
	if key, ok := matchArgument(keyword, formats); ok {
		return formats[key], ""
	}
	return "", "invalid argument " + coreutils.QuoteAlways(keyword) + " for " + coreutils.QuoteAlways(option)
}

// dateToShow is the time to print: -r's, -d's, the one just set, or now.
// The status is non-zero when it could not be had, its error reported.
func dateToShow(env *coreutils.Env, o dateOptions) (time.Time, int) {
	now := env.Sys.Now()
	if o.utc {
		now = now.UTC()
	}
	switch {
	case o.reference != "":
		return referenceTime(env, o.reference)
	case o.dateGiven:
		return parsedDate(env, o.date, now)
	case o.set != "":
		return setDate(env, o.set, now, parseDateString)
	case o.setOperand != "":
		return setDate(env, o.setOperand, now, parseSetOperand)
	}
	return now, 0
}

// referenceTime is FILE's modification time.
func referenceTime(env *coreutils.Env, file string) (time.Time, int) {
	fi, err := env.FS.Stat(file)
	if err != nil {
		return time.Time{}, coreutils.ReportFile(env, "date", file, coreutils.CleanErr(err))
	}
	return fi.ModTime(), 0
}

// parsedDate is -d's STRING read relative to now; unreadable, it is
// reported as an invalid date.
func parsedDate(env *coreutils.Env, s string, now time.Time) (time.Time, int) {
	t, err := parseDateString(s, now)
	if err != nil {
		return t, coreutils.Report(env, "date", errors.New("invalid date "+coreutils.QuoteAlways(s)))
	}
	return t, 0
}

// setDate reads s with parse and sets the clock to it.
func setDate(env *coreutils.Env, s string, now time.Time, parse func(string, time.Time) (time.Time, error)) (time.Time, int) {
	t, err := parse(s, now)
	if err != nil {
		return t, coreutils.Report(env, "date", errors.New("invalid date "+coreutils.QuoteAlways(s)))
	}
	if err := env.Sys.SetTime(t); err != nil {
		return t, coreutils.Report(env, "date", errors.New("cannot set date: "+coreutils.ErrText(err)))
	}
	return t, 0
}

// bind defines date's options on fs.
func (o *dateOptions) bind(fs *flag.FlagSet) {
	fs.BoolVar(&o.utc, "u", false, "print or set Coordinated Universal Time (UTC)")
	fs.BoolVar(&o.utc, "utc", false, "same as -u")
	fs.BoolVar(&o.utc, "universal", false, "same as -u")
	fs.BoolVar(&o.rfcEmail, "R", false, "output in RFC 5322 format")
	fs.BoolVar(&o.rfcEmail, "rfc-email", false, "same as -R")
	fs.StringVar(&o.iso, "iso-8601", "", "output in ISO 8601 format: date, hours, minutes, seconds or ns (-I[FMT])")
	fs.StringVar(&o.rfc3339, "rfc-3339", "", "output in RFC 3339 format: date, seconds or ns")
	fs.StringVar(&o.date, "d", "", "display the time described by STRING, not now")
	fs.StringVar(&o.date, "date", "", "same as -d")
	fs.StringVar(&o.set, "s", "", "set the time described by STRING")
	fs.StringVar(&o.set, "set", "", "same as -s")
	fs.StringVar(&o.reference, "r", "", "display the last modification time of FILE")
	fs.StringVar(&o.reference, "reference", "", "same as -r")
}

// flagWasSet reports whether any of names was given on the command line,
// which an empty value cannot tell.
func flagWasSet(fs *flag.FlagSet, names ...string) bool {
	set := false
	fs.Visit(func(f *flag.Flag) {
		for _, n := range names {
			set = set || f.Name == n
		}
	})
	return set
}
