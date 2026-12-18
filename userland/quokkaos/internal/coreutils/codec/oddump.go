package codec

import (
	"bufio"
	"bytes"
	"context"
	"errors"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// dumper is one od run: it reads the combined input a line's worth at a
// time, prints each line in every type, and abbreviates repeated lines to
// a single "*" unless -v.
type dumper struct {
	ctx       context.Context
	env       *coreutils.Env
	o         odOptions
	in        *chainReader
	out       *bufio.Writer
	block     []byte
	prev      []byte
	offset    uint64
	first     bool
	prevEqual bool
}

// newDumper is a dumper over o's files.
func newDumper(ctx context.Context, env *coreutils.Env, o odOptions) *dumper {
	return &dumper{ctx: ctx, env: env, o: o, in: newChainReader(ctx, env, o.files),
		out: bufio.NewWriter(env.Stdout), block: make([]byte, o.width), prev: make([]byte, o.width),
		offset: o.skip, first: true}
}

// run skips, dumps and prints the final offset. As GNU, nothing is printed
// when no file at all could be opened.
func (d *dumper) run() int {
	defer func() { _ = d.in.Close() }()
	if !d.in.Ready() {
		return 1
	}
	if err := d.skip(); err != nil {
		return coreutils.Report(d.env, odNameInReports, err)
	}
	err := d.dump(d.source())
	d.finish()
	if err != nil {
		return coreutils.Report(d.env, odNameInReports, err)
	}
	if d.in.failed {
		return 1
	}
	return 0
}

// skip discards -j's bytes; past the end of the input is an error.
func (d *dumper) skip() error {
	if d.o.skip == 0 {
		return nil
	}
	n, err := io.CopyN(io.Discard, d.in, int64(d.o.skip)) // #nosec G115 -- sizeArgument refuses values above math.MaxInt64
	if uint64(n) == d.o.skip {                            // #nosec G115 -- CopyN never returns a negative count
		return nil
	}
	if ctxErr := d.ctx.Err(); ctxErr != nil {
		return ctxErr
	}
	if err != nil && !errors.Is(err, io.EOF) {
		return err
	}
	return errSkipPastEnd
}

// source is the input, cut to -N's bytes when given.
func (d *dumper) source() io.Reader {
	if d.o.limit < 0 {
		return d.in
	}
	return io.LimitReader(d.in, d.o.limit)
}

// dump prints r a line's worth at a time until it ends.
func (d *dumper) dump(r io.Reader) error {
	for {
		n, err := io.ReadFull(r, d.block)
		if n > 0 {
			d.writeBlock(n)
		}
		if errors.Is(err, io.EOF) || errors.Is(err, io.ErrUnexpectedEOF) {
			return d.ctx.Err()
		}
		if err != nil {
			return err
		}
	}
}

// writeBlock prints one line's worth of n bytes, or the "*" standing for
// a run of lines equal to the one before.
func (d *dumper) writeBlock(n int) {
	clear(d.block[n:])
	if d.repeats(n) {
		if !d.prevEqual {
			_, _ = d.out.WriteString("*\n")
		}
		d.prevEqual = true
	} else {
		d.prevEqual = false
		writeOdLines(d.out, d.o, d.offset, d.block, n)
	}
	copy(d.prev, d.block)
	d.first = false
	d.offset += uint64(n) // #nosec G115 -- n is a block length, never negative
}

// repeats is whether a full line equals the one before (and -v is off).
func (d *dumper) repeats(n int) bool {
	return !d.o.verbose && !d.first && n == len(d.block) && bytes.Equal(d.block, d.prev)
}

// finish prints the offset the input ended at and flushes.
func (d *dumper) finish() {
	if d.o.addr.width > 0 {
		_, _ = d.out.WriteString(formatAddress(d.o.addr, d.offset) + "\n")
	}
	_ = d.out.Flush()
}
