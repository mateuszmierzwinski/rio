package codec

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// cksumTool is cksum: the POSIX CRC and size of each input, "CRC SIZE name".
type cksumTool struct{}

// Run prints each input's CRC.
func (cksumTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	fs := getopt.NewFlagSet("cksum", "cksum [FILE]...", env.Stderr)
	files, err := getopt.Parse(fs, args, "", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	return checksumInputs(ctx, env, "cksum", files, func() checksummer { return &posixCRC{} })
}

// sumTool is sum: the BSD checksum (the default, -r) or the System V one
// (-s) of each input, with its size in blocks.
type sumTool struct{}

// Run prints each input's checksum.
func (sumTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	var bsd, sysv bool
	fs := getopt.NewFlagSet("sum", "sum [-r|-s] [FILE]...", env.Stderr)
	fs.BoolVar(&bsd, "r", false, "use the BSD algorithm, 1K blocks (the default)")
	boolFlag(fs, &sysv, "use the System V algorithm, 512-byte blocks", "s", "sysv")
	files, err := getopt.Parse(fs, args, "rs", "")
	if err != nil {
		return getopt.ExitStatus(err)
	}
	newSum := func() checksummer { return &bsdSum{} }
	if sysv {
		newSum = func() checksummer { return &sysvSum{} }
	}
	return checksumInputs(ctx, env, "sum", files, newSum)
}

// checksumInputs runs a fresh checksummer over each input and prints its
// line, followed by the operand's name when there was one.
func checksumInputs(ctx context.Context, env *coreutils.Env, name string, files []string,
	newSum func() checksummer) int {
	return coreutils.ForEachInput(env, name, files, func(r io.Reader, file string) error {
		s := newSum()
		if _, err := io.CopyBuffer(s, ctxReader{ctx: ctx, r: r}, make([]byte, readChunk)); err != nil {
			return err
		}
		_, err := io.WriteString(env.Stdout, formatSumLine(s.Line(), file, len(files) > 0))
		return err
	})
}
