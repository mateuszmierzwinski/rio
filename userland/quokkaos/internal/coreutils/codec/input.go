package codec

import (
	"context"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// readChunk is the size the encoders read their input in.
const readChunk = 32 << 10

// ctxReader is a reader that stops with ctx's error once ctx ends, so a
// command reading an endless standard input can be cancelled.
type ctxReader struct {
	ctx context.Context
	r   io.Reader
}

// Read is the underlying Read, unless ctx has ended.
func (c ctxReader) Read(p []byte) (int, error) {
	if err := c.ctx.Err(); err != nil {
		return 0, err
	}
	return c.r.Read(p)
}

// openInput opens one operand: standard input for "-" (which is not
// closed), a file through env's file system otherwise. Reads stop when ctx
// ends.
func openInput(ctx context.Context, env *coreutils.Env, file string) (io.ReadCloser, error) {
	if file == coreutils.Stdin {
		return io.NopCloser(ctxReader{ctx: ctx, r: env.Stdin}), nil
	}
	r, err := env.FS.Open(file)
	if err != nil {
		return nil, err
	}
	return readCloser{Reader: ctxReader{ctx: ctx, r: r}, Closer: r}, nil
}

// operandsOrStdin is the operands, or "-" alone when there are none.
func operandsOrStdin(files []string) []string {
	if len(files) == 0 {
		return []string{coreutils.Stdin}
	}
	return files
}

// chainReader is od's input: every operand read one after the other as one
// stream. A file that cannot be opened or read is reported ("od: file:
// reason") and skipped, and failed is set.
type chainReader struct {
	ctx    context.Context
	env    *coreutils.Env
	files  []string
	cur    io.ReadCloser
	name   string
	failed bool
}

// newChainReader is a chainReader over files ("-" when there are none).
func newChainReader(ctx context.Context, env *coreutils.Env, files []string) *chainReader {
	return &chainReader{ctx: ctx, env: env, files: operandsOrStdin(files)}
}

// Read reads from the current file, moving on to the next at its end.
func (c *chainReader) Read(p []byte) (int, error) {
	for c.Ready() {
		n, err := c.cur.Read(p)
		if err != nil {
			c.endFile(err)
		}
		if n > 0 || c.ctx.Err() != nil {
			return n, c.ctx.Err()
		}
	}
	return 0, io.EOF
}

// Ready opens the next file that can be opened when none is open; false
// when no file is left.
func (c *chainReader) Ready() bool {
	for c.cur == nil && len(c.files) > 0 {
		c.name, c.files = c.files[0], c.files[1:]
		r, err := openInput(c.ctx, c.env, c.name)
		if err != nil {
			c.report(err)
			continue
		}
		c.cur = r
	}
	return c.cur != nil
}

// endFile closes the current file, reporting err unless it is the end.
func (c *chainReader) endFile(err error) {
	if err != io.EOF && c.ctx.Err() == nil {
		c.report(err)
	}
	_ = c.cur.Close()
	c.cur = nil
}

// report prints one file's failure and remembers it.
func (c *chainReader) report(err error) {
	coreutils.ReportFile(c.env, odNameInReports, c.name, coreutils.CleanErr(err))
	c.failed = true
}

// Close closes the file still open, if any.
func (c *chainReader) Close() error {
	if c.cur == nil {
		return nil
	}
	err := c.cur.Close()
	c.cur = nil
	return err
}
