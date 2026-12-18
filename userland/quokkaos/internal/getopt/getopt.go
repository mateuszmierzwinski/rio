// Package getopt reads a command's options the way getopt and GNU tools do,
// on top of the standard flag package: options anywhere among the operands
// (`ping host -c 3`), clustered short options split first (`netstat -tulpn`,
// `ping -c4`), and everything after `--` an operand. QuokkaOS's multi-call
// tools (nettools, coreutils) all read their arguments through it.
package getopt

import (
	"errors"
	"flag"
	"fmt"
	"io"
	"strings"
)

// ErrUsage is arguments the command does not take; its usage was printed.
var ErrUsage = errors.New("usage")

// ErrHelp is -h, -help or --help: the usage was printed, and the command
// exits 0, as GNU tools do for --help.
var ErrHelp = errors.New("help requested")

// NewFlagSet is a command's option set: errors and usage go to errOut, and
// a bad option returns an error rather than exiting the process.
func NewFlagSet(name, usage string, errOut io.Writer) *flag.FlagSet {
	fs := flag.NewFlagSet(name, flag.ContinueOnError)
	fs.SetOutput(errOut)
	fs.Usage = func() {
		_, _ = fmt.Fprintf(errOut, "Usage: %s\n\nOptions:\n", usage)
		fs.PrintDefaults()
	}
	return fs
}

// Parse reads options anywhere among the operands and returns the operands.
// bools are the single letters that take no value, values those that do;
// they say how a cluster such as `-tulpn` or `-c4` is split.
func Parse(fs *flag.FlagSet, args []string, bools, values string) ([]string, error) {
	args = ExpandShortFlags(args, bools, values)
	var operands []string
	for {
		if err := fs.Parse(args); err != nil {
			return nil, parseError(err)
		}
		rest := fs.Args()
		if len(rest) == 0 {
			return operands, nil
		}
		if len(args) > 0 && len(rest) < len(args) && args[len(args)-len(rest)-1] == "--" {
			return append(operands, rest...), nil
		}
		operands, args = append(operands, rest[0]), rest[1:]
	}
}

// parseError is what a failed parse means: help asked for, or a bad option.
func parseError(err error) error {
	if errors.Is(err, flag.ErrHelp) {
		return ErrHelp
	}
	return ErrUsage
}

// ExitStatus is the status for an error: 0 for --help, 2 for a usage error
// (whose message the flag package or the caller has printed), 1 otherwise.
func ExitStatus(err error) int {
	if errors.Is(err, ErrHelp) {
		return 0
	}
	if errors.Is(err, ErrUsage) {
		return 2
	}
	return 1
}

// ExpandShortFlags splits clustered short options the way getopt reads
// them, so `-tulpn` is -t -u -l -p -n and `-c4` is -c 4. A word with any
// other letter is left whole, for the flag package to refuse by name.
func ExpandShortFlags(args []string, bools, values string) []string {
	var out []string
	for i, a := range args {
		if a == "--" {
			return append(out, args[i:]...)
		}
		if len(a) <= 2 || a[0] != '-' || a[1] == '-' || !strings.ContainsRune(bools+values, rune(a[1])) {
			out = append(out, a)
			continue
		}
		out = append(out, splitCluster(a[1:], bools, values, a)...)
	}
	return out
}

// splitCluster is one clustered word's options, or the word itself when a
// letter is unknown.
func splitCluster(letters, bools, values, word string) []string {
	var out []string
	for i := 0; i < len(letters); i++ {
		c := letters[i]
		switch {
		case strings.IndexByte(values, c) >= 0:
			out = append(out, "-"+string(c))
			if rest := letters[i+1:]; rest != "" {
				out = append(out, rest)
			}
			return out
		case strings.IndexByte(bools, c) >= 0:
			out = append(out, "-"+string(c))
		default:
			return []string{word}
		}
	}
	return out
}
