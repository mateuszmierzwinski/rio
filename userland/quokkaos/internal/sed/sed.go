package sed

import (
	"context"
	"flag"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// The usage line and the l command's default width.
const (
	sedUsage       = "sed [OPTION]... {script-only-if-no-other-script} [input-file]..."
	defaultLineLen = 70
	shortBools     = "nErszu"
)

// sedTool is sed.
type sedTool struct{}

// Run parses the options and the script, then runs the script over the
// input files (or standard input). The statuses are GNU sed's: 1 for a bad
// option or script, 2 for an unreadable input, 4 for an output error.
func (sedTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseOptions(env, args)
	if err != nil {
		return exitBadUsage
	}
	src, chunks, operands, err := loadScript(env, o, operands)
	if err != nil {
		coreutils.Report(env, "sed", err)
		return exitBadUsage
	}
	prog, err := parseScript(src, o)
	if err != nil {
		return reportScriptError(env, err, src, chunks)
	}
	return newMachine(ctx, env, o, prog).run(operands)
}

// parseOptions reads sed's options; the operands are the script (when no
// -e or -f gave one) and the input files.
func parseOptions(env *coreutils.Env, args []string) (*options, []string, error) {
	o := &options{lineLen: defaultLineLen}
	fs := getopt.NewFlagSet("sed", sedUsage, env.Stderr)
	defineOptions(fs, o)
	operands, err := getopt.Parse(fs, splitInPlace(args), shortBools, valueLetters)
	if err != nil {
		return nil, nil, err
	}
	o.separate = o.separate || o.inPlace
	return o, operands, nil
}

// defineOptions binds every option, short and long, to o.
func defineOptions(fs *flag.FlagSet, o *options) {
	boolOpt(fs, &o.quiet, "quiet: print only what the script prints", "n", "quiet", "silent")
	boolOpt(fs, &o.extended, "use extended regular expressions", "E", "r", "regexp-extended")
	boolOpt(fs, &o.separate, "treat files as separate streams", "s", "separate")
	boolOpt(fs, &o.nullData, "lines end in NUL", "z", "null-data")
	boolOpt(fs, &o.unbuffered, "flush output after each line", "u", "unbuffered")
	boolOpt(fs, &o.posix, "accepted; GNU extensions stay on", "posix")
	boolOpt(fs, &o.sandbox, "refuse the r, R, w and W commands", "sandbox")
	boolOpt(fs, &o.followSymlinks, "-i edits the file a link points to", "follow-symlinks")
	fs.Var(sourceFlag{o: o}, "e", "add the script `SCRIPT`")
	fs.Var(sourceFlag{o: o}, "expression", "add the script `SCRIPT`")
	fs.Var(sourceFlag{o: o, file: true}, "f", "add the script in `FILE`")
	fs.Var(sourceFlag{o: o, file: true}, "file", "add the script in `FILE`")
	fs.Var(inPlaceFlag{o: o}, "in-place", "edit files in place, keeping a backup if `SUFFIX` is given (-i[SUFFIX])")
	fs.IntVar(&o.lineLen, "l", defaultLineLen, "the l command's line-wrap `N`")
	fs.IntVar(&o.lineLen, "line-length", defaultLineLen, "the l command's line-wrap `N`")
}

// boolOpt binds a boolean option under each of its names.
func boolOpt(fs *flag.FlagSet, v *bool, usage string, names ...string) {
	for _, n := range names {
		fs.BoolVar(v, n, false, usage)
	}
}

// sourceFlag is -e or -f: each adds a script source, in order.
type sourceFlag struct {
	o    *options
	file bool
}

func (f sourceFlag) String() string { return "" }

// Set adds the source.
func (f sourceFlag) Set(v string) error {
	f.o.sources = append(f.o.sources, scriptSource{text: v, isFile: f.file})
	return nil
}

// inPlaceFlag is -i/--in-place, its suffix rewritten by splitInPlace.
type inPlaceFlag struct{ o *options }

func (f inPlaceFlag) String() string { return "" }

// Set turns -i on with the suffix.
func (f inPlaceFlag) Set(v string) error {
	f.o.inPlace, f.o.suffix = true, v
	return nil
}

// loadScript joins the -e and -f sources into one script, or takes the
// first operand when there are none, and returns the remaining operands.
func loadScript(env *coreutils.Env, o *options, operands []string) (string, []chunk, []string, error) {
	if len(o.sources) == 0 {
		if len(operands) == 0 {
			return "", nil, nil, ErrNoScript
		}
		o.sources = []scriptSource{{text: operands[0]}}
		operands = operands[1:]
	}
	var b strings.Builder
	var chunks []chunk
	exprs := 0
	for i, s := range o.sources {
		if i > 0 {
			b.WriteByte('\n')
		}
		c, text, err := sourceText(env, s, &exprs)
		if err != nil {
			return "", nil, nil, err
		}
		c.start = b.Len()
		chunks = append(chunks, c)
		b.WriteString(text)
	}
	return b.String(), chunks, operands, nil
}

// sourceText is one source's text and its place for error messages; a -f
// file's final newline is dropped, as the sources are joined by newlines.
func sourceText(env *coreutils.Env, s scriptSource, exprs *int) (chunk, string, error) {
	if !s.isFile {
		*exprs++
		return chunk{expr: *exprs}, s.text, nil
	}
	data, err := readScriptFile(env, s.text)
	if err != nil {
		return chunk{}, "", &fileError{op: "couldn't open file", name: s.text, err: coreutils.CleanErr(err)}
	}
	return chunk{file: s.text}, strings.TrimSuffix(string(data), "\n"), nil
}

// readScriptFile is a -f file's contents; "-" is standard input.
func readScriptFile(env *coreutils.Env, name string) ([]byte, error) {
	if name == coreutils.Stdin {
		return io.ReadAll(env.Stdin)
	}
	return coreutils.ReadFile(env, name)
}
