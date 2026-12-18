package codec

import (
	"bufio"
	"context"
	"errors"
	"flag"
	"io"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// defaultWrap is the encoders' line length without -w, GNU's.
const defaultWrap = 76

// baseTool is base64 or base32: it encodes its input (one file or standard
// input), or decodes it with -d.
type baseTool struct {
	name  string
	codec blockCodec
}

// Run encodes or decodes, streaming: neither direction holds the input.
func (t baseTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, err := t.parseArgs(env, args)
	if err != nil {
		return reportArgError(env, t.name, err)
	}
	in, err := openInput(ctx, env, o.file)
	if err != nil {
		return coreutils.ReportFile(env, t.name, o.file, coreutils.CleanErr(err))
	}
	defer func() { _ = in.Close() }()
	out := bufio.NewWriter(env.Stdout)
	defer func() { _ = out.Flush() }()
	if o.decode {
		err = t.decode(in, out, o.ignoreGarbage)
	} else {
		err = t.encode(in, out, o.wrap)
	}
	return t.resultStatus(env, o.file, err)
}

// parseArgs reads -d, -i and -w and the one operand.
func (t baseTool) parseArgs(env *coreutils.Env, args []string) (baseOptions, error) {
	var o baseOptions
	wrap := strconv.Itoa(defaultWrap)
	fs := getopt.NewFlagSet(t.name, t.name+" [-d] [-i] [-w COLS] [FILE]", env.Stderr)
	boolFlag(fs, &o.decode, "decode data", "d", "decode")
	boolFlag(fs, &o.ignoreGarbage, "when decoding, ignore non-alphabet characters", "i", "ignore-garbage")
	stringFlag(fs, &wrap, "wrap encoded lines after COLS characters (0: no wrapping)", "w", "wrap")
	operands, err := getopt.Parse(fs, args, "di", "w")
	if err != nil {
		return o, err
	}
	if len(operands) > 1 {
		return o, extraOperand(operands[1])
	}
	o.file = coreutils.Stdin
	if len(operands) == 1 {
		o.file = operands[0]
	}
	o.wrap, err = strconv.ParseInt(wrap, 10, 64)
	if err != nil || o.wrap < 0 {
		return o, newArgumentError("invalid wrap size: '%s'", wrap)
	}
	return o, nil
}

// encode streams in through the encoder, wrapped at wrap columns.
func (t baseTool) encode(in io.Reader, out io.Writer, wrap int64) error {
	ww := &wrapWriter{w: out, cols: wrap}
	enc := t.codec.NewEncoder(ww)
	if _, err := io.CopyBuffer(enc, in, make([]byte, readChunk)); err != nil {
		return err
	}
	if err := enc.Close(); err != nil {
		return err
	}
	return ww.Finish()
}

// decode streams in through a quantum decoder.
func (t baseTool) decode(in io.Reader, out io.Writer, ignore bool) error {
	d := newQuantumDecoder(t.codec, ignore, out)
	if _, err := io.CopyBuffer(d, in, make([]byte, readChunk)); err != nil {
		return err
	}
	return d.Finish()
}

// resultStatus is the exit status for how the stream ended: invalid input
// is "base64: invalid input", a read error names the file.
func (t baseTool) resultStatus(env *coreutils.Env, file string, err error) int {
	switch {
	case err == nil:
		return 0
	case errors.Is(err, errInvalidInput):
		return coreutils.Report(env, t.name, err)
	}
	return coreutils.ReportFile(env, t.name, file, coreutils.CleanErr(err))
}

// boolFlag binds a short and a long name to one boolean option.
func boolFlag(fs *flag.FlagSet, p *bool, usage string, names ...string) {
	for _, n := range names {
		fs.BoolVar(p, n, false, usage)
	}
}

// stringFlag binds a short and a long name to one string option, keeping
// the default already in *p.
func stringFlag(fs *flag.FlagSet, p *string, usage string, names ...string) {
	for _, n := range names {
		fs.StringVar(p, n, *p, usage)
	}
}
