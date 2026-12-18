package fields

import (
	"context"
	"errors"
	"flag"
	"io"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	splitUsage = "split [OPTION]... [FILE [PREFIX]]"
	// splitLines is how many lines a piece holds by default.
	splitLines = 1000
	// splitBlock is how much -b reads at a time.
	splitBlock = 64 << 10
)

// splitTool is split: it writes its input in pieces named PREFIXaa,
// PREFIXab and so on.
type splitTool struct{}

// Run splits, streaming.
func (splitTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, err := parseSplitArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	r, closeIn, err := openInput(env, o.input)
	if err != nil {
		return reportErr(env, "split", err)
	}
	defer closeIn()
	s := &splitter{env: env, names: newSuffixGen(o), inFile: o.input}
	if o.input == coreutils.Stdin {
		s.inFile = ""
	}
	if err := s.split(ctx, r, o); err != nil {
		return reportErr(env, "split", err)
	}
	return 0
}

// split writes r in pieces of the size o asks, then closes the last piece.
func (s *splitter) split(ctx context.Context, r io.Reader, o splitOptions) error {
	var err error
	if o.bytes > 0 {
		err = s.splitBytes(ctx, r, o.bytes)
	} else {
		err = s.splitLines(ctx, r, o.lines)
	}
	if cerr := s.closeCurrent(); err == nil {
		err = cerr
	}
	return err
}

// parseSplitArgs reads split's options and its FILE and PREFIX.
func parseSplitArgs(env *coreutils.Env, args []string) (splitOptions, error) {
	fs := getopt.NewFlagSet("split", splitUsage, env.Stderr)
	f := defineSplitFlags(fs)
	operands, err := getopt.Parse(fs, args, "d", "lba")
	if err != nil {
		return splitOptions{}, err
	}
	if err := checkSplitOperands(f, operands); err != nil {
		usageError(env, "split", err)
		return splitOptions{}, getopt.ErrUsage
	}
	o, err := f.options(operands)
	if err != nil {
		reportErr(env, "split", err)
		return splitOptions{}, err
	}
	return o, nil
}

// defineSplitFlags defines split's options on fs.
func defineSplitFlags(fs *flag.FlagSet) *splitFlags {
	f := &splitFlags{}
	varOption(fs, &f.lines, "put NUMBER lines/records per output file", "l", "lines")
	varOption(fs, &f.bytes, "put SIZE bytes per output file", "b", "bytes")
	varOption(fs, &f.suffixLen, "generate suffixes of length N (default 2)", "a", "suffix-length")
	boolOption(fs, &f.numeric, "use numeric suffixes starting at 0, not alphabetic", "d", "numeric-suffixes")
	fs.StringVar(&f.extra, "additional-suffix", "", "append an additional SUFFIX to file names")
	return f
}

// checkSplitOperands refuses -l with -b, a third operand and a suffix holding a '/'.
func checkSplitOperands(f *splitFlags, operands []string) error {
	switch {
	case f.lines.set && f.bytes.set:
		return errSplitWays
	case len(operands) > 2:
		return operandError{extra: true, operand: operands[2]}
	case strings.Contains(f.extra, "/"):
		return suffixSlashError(f.extra)
	}
	return nil
}

// options checks the values as read and takes FILE and PREFIX.
func (f *splitFlags) options(operands []string) (splitOptions, error) {
	o := splitOptions{lines: splitLines, suffixLen: 2, autoSuffix: !f.suffixLen.set, numeric: f.numeric,
		extra: f.extra, prefix: "x", input: coreutils.Stdin}
	var err error
	if o, err = f.sizes(o); err != nil {
		return o, err
	}
	if len(operands) > 0 {
		o.input = operands[0]
	}
	if len(operands) > 1 {
		o.prefix = operands[1]
	}
	return o, nil
}

// sizes reads -l, -b and -a into o.
func (f *splitFlags) sizes(o splitOptions) (splitOptions, error) {
	var err error
	if f.lines.set {
		o.lines, err = parseCount(f.lines.val, "number of lines")
	}
	if err == nil && f.bytes.set {
		o.lines = 0
		o.bytes, err = parseSize(f.bytes.val)
	}
	if err == nil && f.suffixLen.set {
		var n int64
		n, err = parseCount(f.suffixLen.val, "suffix length")
		o.suffixLen = int(min(n, 64))
	}
	return o, err
}

// splitLines writes n lines to each piece.
func (s *splitter) splitLines(ctx context.Context, r io.Reader, n int64) error {
	src := newRecordSource(r, "", '\n')
	for {
		rec, ok, err := src.nextRaw(ctx)
		if err != nil || !ok {
			return err
		}
		if err := s.write([]byte(rec), 1, s.written == n); err != nil {
			return err
		}
	}
}

// splitBytes writes n bytes to each piece.
func (s *splitter) splitBytes(ctx context.Context, r io.Reader, n int64) error {
	buf := make([]byte, splitBlock)
	for {
		if err := ctx.Err(); err != nil {
			return err
		}
		k, err := r.Read(buf)
		if werr := s.writeSpread(buf[:k], n); werr != nil {
			return werr
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
	}
}

// writeSpread writes data across pieces of n bytes.
func (s *splitter) writeSpread(data []byte, n int64) error {
	for len(data) > 0 {
		rotate := s.written == n
		room := n - s.written
		if rotate {
			room = n
		}
		k := min(int64(len(data)), room)
		if err := s.write(data[:k], k, rotate); err != nil {
			return err
		}
		data = data[k:]
	}
	return nil
}

// write writes data into the current piece, moving to the next one first
// when there is none yet or rotate is set; units is what data counts
// toward the piece's size (bytes, or one line).
func (s *splitter) write(data []byte, units int64, rotate bool) error {
	if s.cur == nil || rotate {
		if err := s.nextPiece(); err != nil {
			return err
		}
	}
	if _, err := s.cur.Write(data); err != nil {
		return err
	}
	s.written += units
	return nil
}

// nextPiece closes the current piece and opens the next, refusing a name
// that is the input itself (a link to it included).
func (s *splitter) nextPiece() error {
	if err := s.closeCurrent(); err != nil {
		return err
	}
	name, err := s.names.next()
	if err != nil {
		return err
	}
	if s.isInput(name) {
		return overwriteError(name)
	}
	f, err := openOutput(s.env, name)
	if err != nil {
		return err
	}
	s.cur, s.written = f, 0
	return nil
}

// isInput is whether the file at name is the input file.
func (s *splitter) isInput(name string) bool {
	if s.inFile == "" {
		return false
	}
	in, err1 := s.env.FS.Stat(s.inFile)
	out, err2 := s.env.FS.Stat(name)
	if err1 != nil || err2 != nil {
		return false
	}
	mi, mo := coreutils.MetaOf(in), coreutils.MetaOf(out)
	return mi.Ino == mo.Ino && mi.Dev == mo.Dev
}

// closeCurrent closes the piece being written, if any.
func (s *splitter) closeCurrent() error {
	if s.cur == nil {
		return nil
	}
	err := s.cur.Close()
	s.cur = nil
	return err
}

// newSuffixGen names pieces as o asks: letters or (-d) digits, of
// o.suffixLen, widening when -a was not given.
func newSuffixGen(o splitOptions) *suffixGen {
	alphabet := "abcdefghijklmnopqrstuvwxyz"
	if o.numeric {
		alphabet = "0123456789"
	}
	return &suffixGen{prefix: o.prefix, alphabet: alphabet, extra: o.extra, idx: make([]int, o.suffixLen),
		auto: o.autoSuffix}
}

// next is the next piece's name; errSuffixesExhausted past the last.
func (g *suffixGen) next() (string, error) {
	if g.started && !g.increment() {
		return "", errSuffixesExhausted
	}
	g.started = true
	return g.name(), nil
}

// increment moves the suffix on by one; false when it overflows.
func (g *suffixGen) increment() bool {
	for i := len(g.idx) - 1; i >= 0; i-- {
		g.idx[i]++
		if g.idx[i] < len(g.alphabet) {
			g.widenIfDue()
			return true
		}
		g.idx[i] = 0
	}
	return false
}

// widenIfDue is GNU's automatic suffix length: when the first letter
// reaches the alphabet's last, it joins the prefix and the suffix grows by
// one (xyz is followed by xzaaa).
func (g *suffixGen) widenIfDue() {
	last := len(g.alphabet) - 1
	if !g.auto || g.idx[0] != last {
		return
	}
	g.prefix += g.alphabet[last:]
	g.idx = make([]int, len(g.idx)+1)
}

// name is the current piece's file name.
func (g *suffixGen) name() string {
	var b strings.Builder
	b.WriteString(g.prefix)
	for _, i := range g.idx {
		b.WriteByte(g.alphabet[i])
	}
	b.WriteString(g.extra)
	return b.String()
}
