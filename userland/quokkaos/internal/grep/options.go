package grep

import (
	"flag"
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// The usage line, and getopt's split of short option clusters: the letters
// that take no value, then those that do.
const (
	grepUsage   = "grep [OPTION]... PATTERNS [FILE]..."
	shortBools  = "EFGPiywxvclLoqsnbHhZzTarRIU"
	shortValues = "efmABC"
)

// parseArgs reads grep's options; the operands come back as they were
// given, the pattern among them when no -e or -f was.
func parseArgs(env *coreutils.Env, args []string, mode matchMode) (*options, []string, error) {
	o := &options{mode: mode, maxCount: -1, after: notGiven, before: notGiven, context: notGiven}
	fs := getopt.NewFlagSet("grep", grepUsage, env.Stderr)
	registerMatchFlags(fs, o)
	registerOutputFlags(fs, o)
	registerContextFlags(fs, o)
	registerFileFlags(fs, o)
	operands, err := getopt.Parse(fs, normalizeArgs(args), shortBools, shortValues)
	if err != nil {
		return nil, nil, err
	}
	return o, operands, settle(o)
}

// registerMatchFlags binds the options that say what a match is.
func registerMatchFlags(fs *flag.FlagSet, o *options) {
	varFlag(fs, setFlag[matchMode]{&o.mode, modeExtended}, "PATTERNS are extended regular expressions", "E", "extended-regexp")
	varFlag(fs, setFlag[matchMode]{&o.mode, modeFixed}, "PATTERNS are strings", "F", "fixed-strings")
	varFlag(fs, setFlag[matchMode]{&o.mode, modeBasic}, "PATTERNS are basic regular expressions", "G", "basic-regexp")
	varFlag(fs, setFlag[matchMode]{&o.mode, modePerl}, "PATTERNS are Perl regular expressions (not supported)", "P", "perl-regexp")
	varFlag(fs, listFlag{&o.patterns}, "use PATTERNS for matching", "e", "regexp")
	varFlag(fs, listFlag{&o.patternFiles}, "take PATTERNS from FILE", "f", "file")
	varFlag(fs, setFlag[bool]{&o.ignoreCase, true}, "ignore case distinctions", "i", "y", "ignore-case")
	varFlag(fs, setFlag[bool]{&o.ignoreCase, false}, "do not ignore case distinctions", "no-ignore-case")
	boolVar(fs, &o.wordRegexp, "match only whole words", "w", "word-regexp")
	boolVar(fs, &o.lineRegexp, "match only whole lines", "x", "line-regexp")
	boolVar(fs, &o.invert, "select non-matching lines", "v", "invert-match")
}

// registerOutputFlags binds the options that shape what is printed.
func registerOutputFlags(fs *flag.FlagSet, o *options) {
	boolVar(fs, &o.count, "print only a count of selected lines per FILE", "c", "count")
	boolVar(fs, &o.listMatch, "print only names of FILEs with selected lines", "l", "files-with-matches")
	boolVar(fs, &o.listNoMatch, "print only names of FILEs with no selected lines", "L", "files-without-match")
	boolVar(fs, &o.only, "show only nonempty parts of lines that match", "o", "only-matching")
	boolVar(fs, &o.quiet, "suppress all normal output", "q", "quiet", "silent")
	boolVar(fs, &o.noMessages, "suppress error messages", "s", "no-messages")
	boolVar(fs, &o.lineNumber, "print line number with output lines", "n", "line-number")
	boolVar(fs, &o.byteOffset, "print the byte offset with output lines", "b", "byte-offset")
	varFlag(fs, setFlag[nameMode]{&o.names, namesShown}, "print file name with output lines", "H", "with-filename")
	varFlag(fs, setFlag[nameMode]{&o.names, namesHidden}, "suppress the file name prefix on output", "h", "no-filename")
	fs.StringVar(&o.label, "label", "", "use LABEL as the standard input file name prefix")
	boolVar(fs, &o.nullName, "print 0 byte after FILE name", "Z", "null")
	boolVar(fs, &o.nullData, "a data line ends in 0 byte, not newline", "z", "null-data")
	boolVar(fs, &o.initialTab, "make tabs line up (if needed)", "T", "initial-tab")
	varFlag(fs, colorFlag{&o.color}, "accepted; output is never coloured", "color", "colour")
	boolVar(fs, &o.lineBuffered, "flush output on every line", "line-buffered")
	boolVar(fs, &o.binaryNoop, "accepted; files are always read as binary", "U", "binary")
}

// registerContextFlags binds -m and the context options.
func registerContextFlags(fs *flag.FlagSet, o *options) {
	intVar(fs, &o.maxCount, -1, "stop after NUM selected lines", "m", "max-count")
	intVar(fs, &o.after, notGiven, "print NUM lines of trailing context", "A", "after-context")
	intVar(fs, &o.before, notGiven, "print NUM lines of leading context", "B", "before-context")
	intVar(fs, &o.context, notGiven, "print NUM lines of output context", "C", "context")
}

// registerFileFlags binds the options that say which files are read and how.
func registerFileFlags(fs *flag.FlagSet, o *options) {
	varFlag(fs, setFlag[recurseMode]{&o.recurse, recursePhysical}, "search directories, skipping links below them", "r", "recursive")
	varFlag(fs, setFlag[recurseMode]{&o.recurse, recurseLogical}, "likewise, but follow all symlinks", "R", "dereference-recursive")
	varFlag(fs, listFlag{&o.includes}, "search only files that match GLOB", "include")
	varFlag(fs, listFlag{&o.excludes}, "skip files that match GLOB", "exclude")
	varFlag(fs, listFlag{&o.excludeDirs}, "skip directories that match GLOB", "exclude-dir")
	varFlag(fs, setFlag[binaryMode]{&o.binary, binaryText}, "equivalent to --binary-files=text", "a", "text")
	varFlag(fs, setFlag[binaryMode]{&o.binary, binaryWithoutMatch}, "equivalent to --binary-files=without-match", "I")
	varFlag(fs, binaryFilesFlag{&o.binary}, "assume that binary files are TYPE", "binary-files")
}

// settle checks what the flag package cannot and resolves the defaults
// that depend on other options: -C under -A and -B, no context for -o.
func settle(o *options) error {
	if o.mode == modePerl {
		return errPerl
	}
	for _, n := range []int{o.after, o.before, o.context} {
		if n < 0 && n != notGiven {
			return fmt.Errorf("%d: %w", n, errContextLength)
		}
	}
	o.after = contextOrDefault(o.after, o.context)
	o.before = contextOrDefault(o.before, o.context)
	if o.only {
		o.after, o.before = 0, 0
	}
	return nil
}
