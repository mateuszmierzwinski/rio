package fileops

import (
	"context"
	"errors"
	"io"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

const (
	// ddDefaultBlock is dd's block size when none is given.
	ddDefaultBlock = 512
	// maxReadErrors is how many read errors in a row conv=noerror rides
	// over before giving up: input that cannot be read past (no lseek on
	// a pipe) would otherwise fail for ever.
	maxReadErrors = 16
	// zeroChunk is the size of the zero blocks a seek past the end writes.
	zeroChunk = 64 << 10
)

// ddTool copies and converts blocks, as GNU dd.
type ddTool struct{}

// ddJob is one dd run: its options, its two ends and what it counted.
// pending holds output not yet making a whole obs-sized record.
type ddJob struct {
	ctx     context.Context
	env     *coreutils.Env
	o       ddOptions
	in      io.Reader
	out     io.Writer
	stats   ddStats
	pending []byte
	// readErrors is the read errors in a row so far.
	readErrors int
}

// ddOutput is dd's output file. The kernel has no ftruncate, so a seek
// (keep the first seek blocks, drop the rest) and conv=notrunc (keep what
// lies beyond the data too) are done by rewriting: the file is opened
// truncated, the kept prefix written back, then the data, then under
// notrunc the old tail. notrunc therefore holds the old file in memory.
type ddOutput struct {
	w       io.WriteCloser
	old     []byte
	offset  int64
	written int64
}

// Run copies standard input (or if=) to standard output (or of=) and
// prints the summary.
func (ddTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, err := parseDD(args)
	if err != nil {
		return usageFail(env, "dd", err.Error())
	}
	start := env.Sys.Now()
	in, closeIn, err := openDDInput(env, o)
	if err != nil {
		return fail(env, "dd", "failed to open", o.inFile, err)
	}
	defer closeIn()
	out, err := openDDOutput(ctx, env, o)
	if err != nil {
		return fail(env, "dd", "failed to open", o.outFile, err)
	}
	j := &ddJob{ctx: ctx, env: env, o: o, in: in, out: out}
	status := j.skipInput() | j.copy()
	if err := out.Close(); err != nil {
		status |= fail(env, "dd", errWritingPhrase, o.outFile, err)
	}
	writeDDSummary(env.Stderr, j.stats, o.status, env.Sys.Now().Sub(start).Seconds())
	return status
}

// openDDInput opens if=, or standard input.
func openDDInput(env *coreutils.Env, o ddOptions) (io.Reader, func(), error) {
	if o.inFile == "" {
		return env.Stdin, func() { /* standard input is the caller's to close */ }, nil
	}
	r, err := env.FS.Open(o.inFile)
	if err != nil {
		return nil, nil, err
	}
	return r, func() { _ = r.Close() }, nil
}

// openDDOutput opens of= (rewriting what seek and notrunc keep), or
// standard output, where seek has nothing to keep.
func openDDOutput(ctx context.Context, env *coreutils.Env, o ddOptions) (io.WriteCloser, error) {
	if o.outFile == "" {
		return &ddOutput{w: nopCloser{env.Stdout}}, nil
	}
	offset := o.seek * o.obs
	old, err := readKept(env, o, offset)
	if err != nil {
		return nil, err
	}
	w, err := env.FS.OpenFile(o.outFile, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o666)
	if err != nil {
		return nil, err
	}
	out := &ddOutput{w: w, old: old, offset: offset}
	if err := out.writePrefix(ctx); err != nil {
		_ = w.Close()
		return nil, err
	}
	if !o.conv.notrunc {
		out.old = nil
	}
	return out, nil
}

// readKept is the part of the existing output to keep: all of it under
// notrunc, the first offset bytes for a seek, none otherwise (or when
// there is no file yet).
func readKept(env *coreutils.Env, o ddOptions, offset int64) ([]byte, error) {
	if !o.conv.notrunc && offset == 0 {
		return nil, nil
	}
	r, err := env.FS.Open(o.outFile)
	if isNotExist(err) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	defer func() { _ = r.Close() }()
	if o.conv.notrunc {
		return io.ReadAll(r)
	}
	return io.ReadAll(io.LimitReader(r, offset))
}

// writePrefix writes back the kept prefix, padded with zeros up to the
// seek offset when the old file was shorter.
func (d *ddOutput) writePrefix(ctx context.Context) error {
	kept := d.old[:min(int64(len(d.old)), d.offset)]
	if _, err := d.w.Write(kept); err != nil {
		return err
	}
	zeros := make([]byte, zeroChunk)
	for left := d.offset - int64(len(kept)); left > 0; left -= int64(len(zeros)) {
		if err := ctx.Err(); err != nil {
			return err
		}
		if _, err := d.w.Write(zeros[:min(left, int64(len(zeros)))]); err != nil {
			return err
		}
	}
	return nil
}

// Write writes data, counting it.
func (d *ddOutput) Write(p []byte) (int, error) {
	n, err := d.w.Write(p)
	d.written += int64(n)
	return n, err
}

// Close writes back the old tail under notrunc, then closes the file.
func (d *ddOutput) Close() error {
	var err error
	if end := d.offset + d.written; end < int64(len(d.old)) {
		_, err = d.w.Write(d.old[end:])
	}
	if cerr := d.w.Close(); err == nil {
		err = cerr
	}
	return err
}

// nopCloser is standard output as a WriteCloser.
type nopCloser struct{ io.Writer }

// Close does nothing: standard output is not dd's to close.
func (nopCloser) Close() error { return nil }

// skipInput reads and drops skip input blocks; input that ends first is
// reported, and the copy then finds nothing left, as GNU's does.
func (j *ddJob) skipInput() int {
	want := j.o.skip * j.o.ibs
	if want == 0 {
		return 0
	}
	n, err := io.CopyN(io.Discard, ctxReader{ctx: j.ctx, r: j.in}, want)
	if n < want && (err == nil || errors.Is(err, io.EOF)) {
		_ = failPlain(j.env, "dd", coreutils.QuoteAlways(j.inName())+": cannot skip to specified offset")
		return 0
	}
	if err != nil && !errors.Is(err, io.EOF) {
		return fail(j.env, "dd", "error reading", j.inName(), err)
	}
	return 0
}

// copy reads count records (or to the end) and writes them out.
func (j *ddJob) copy() int {
	buf := make([]byte, j.o.ibs)
	status := 0
	for j.o.count < 0 || j.stats.fullIn+j.stats.partIn < j.o.count {
		if err := j.ctx.Err(); err != nil {
			return failPlain(j.env, "dd", err.Error())
		}
		n, err := readRecord(j.in, buf)
		if err != nil && !errors.Is(err, io.EOF) {
			status = fail(j.env, "dd", "error reading", j.inName(), err)
			if j.givesUp() {
				break
			}
			continue
		}
		j.readErrors = 0
		if n == 0 {
			break
		}
		if werr := j.record(buf, n); werr != nil {
			return fail(j.env, "dd", errWritingPhrase, j.outName(), werr)
		}
	}
	if err := j.flush(); err != nil {
		return fail(j.env, "dd", errWritingPhrase, j.outName(), err)
	}
	return status
}

// readRecord is one read of up to len(buf) bytes, as dd's read(2): a
// short read is a partial record. A reader answering 0 bytes and no
// error is asked again.
func readRecord(r io.Reader, buf []byte) (int, error) {
	for {
		n, err := r.Read(buf)
		if n > 0 {
			return n, nil
		}
		if err != nil {
			return 0, err
		}
	}
}

// record counts one input record of n bytes in buf, pads it under
// conv=sync, converts its case and passes it on.
func (j *ddJob) record(buf []byte, n int) error {
	if int64(n) == j.o.ibs {
		j.stats.fullIn++
	} else {
		j.stats.partIn++
	}
	if j.o.conv.sync {
		clear(buf[n:])
		n = len(buf)
	}
	block := buf[:n]
	caseConvert(block, j.o.conv.ucase, j.o.conv.lcase)
	if j.o.bsGiven {
		return j.write(block)
	}
	j.pending = append(j.pending, block...)
	for int64(len(j.pending)) >= j.o.obs {
		if err := j.write(j.pending[:j.o.obs]); err != nil {
			return err
		}
		j.pending = append(j.pending[:0], j.pending[j.o.obs:]...)
	}
	return nil
}

// flush writes what is left as a final partial record.
func (j *ddJob) flush() error {
	if len(j.pending) == 0 {
		return nil
	}
	err := j.write(j.pending)
	j.pending = nil
	return err
}

// write writes one output record, counting it whole or partial.
func (j *ddJob) write(p []byte) error {
	n, err := j.out.Write(p)
	j.stats.bytes += int64(n)
	if int64(len(p)) == j.o.obs {
		j.stats.fullOut++
	} else {
		j.stats.partOut++
	}
	return err
}

// inName is the input as dd names it in messages.
func (j *ddJob) inName() string {
	if j.o.inFile == "" {
		return "standard input"
	}
	return j.o.inFile
}

// outName is the output as dd names it in messages.
func (j *ddJob) outName() string {
	if j.o.outFile == "" {
		return "standard output"
	}
	return j.o.outFile
}

// givesUp counts a read error and says whether the copy stops: at once
// without conv=noerror, after maxReadErrors in a row with it.
func (j *ddJob) givesUp() bool {
	j.readErrors++
	return !j.o.conv.noerror || j.readErrors >= maxReadErrors
}
