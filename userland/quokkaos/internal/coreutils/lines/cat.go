package lines

import (
	"bufio"
	"context"
	"errors"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const catUsage = "cat [-AbeEnstTuv] [file]..."

// catTool concatenates its inputs to standard output; with options it
// numbers, squeezes and shows lines, a buffer at a time whatever their
// length.
type catTool struct{}

// Run is cat.
func (catTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, files, err := parseCatArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	s := newSession(ctx, env, "cat")
	s.flushOnRead = true
	st := &catState{opts: o}
	return s.finish(s.each(files, func(r io.Reader, _ string) error {
		if o == (catOptions{}) {
			_, err := io.Copy(s.out, r)
			return err
		}
		return st.copy(s.out, r)
	}))
}

// parseCatArgs reads cat's switches; -A is -vET, -e is -vE, -t is -vT
// and -u is accepted and ignored, as GNU's is.
func parseCatArgs(env *coreutils.Env, args []string) (catOptions, []string, error) {
	fs := getopt.NewFlagSet("cat", catUsage, env.Stderr)
	var o catOptions
	var all, e, t, u bool
	boolFlag(fs, &o.number, "n", "number", "number all output lines")
	boolFlag(fs, &o.nonblank, "b", "number-nonblank", "number nonempty output lines")
	boolFlag(fs, &o.squeeze, "s", "squeeze-blank", "suppress repeated empty lines")
	boolFlag(fs, &o.ends, "E", "show-ends", "show $ at the end of each line")
	boolFlag(fs, &o.tabs, "T", "show-tabs", "show tabs as ^I")
	boolFlag(fs, &o.nonprint, "v", "show-nonprinting", "use ^ and M- notation")
	boolFlag(fs, &all, "A", "show-all", "equivalent to -vET")
	boolFlag(fs, &e, "e", "", "equivalent to -vE")
	boolFlag(fs, &t, "t", "", "equivalent to -vT")
	boolFlag(fs, &u, "u", "", "(ignored)")
	files, err := getopt.Parse(fs, args, "AbeEnstTuv", "")
	o.ends = o.ends || all || e
	o.tabs = o.tabs || all || t
	o.nonprint = o.nonprint || all || e || t
	return o, files, err
}

// copy writes r as the options show it, a buffer-sized piece at a time: a
// line longer than the buffer arrives in several pieces, and only the
// first is numbered.
func (st *catState) copy(w *bufio.Writer, r io.Reader) error {
	br := bufio.NewReaderSize(r, bufSize)
	for {
		piece, err := br.ReadSlice('\n')
		if len(piece) > 0 {
			st.piece(w, piece)
		}
		if werr := writeErr(w); werr != nil {
			return werr
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil && !errors.Is(err, bufio.ErrBufferFull) {
			return err
		}
	}
}

// piece writes one piece of a line: its number when it starts the line
// (unless squeezed away), its bytes made visible, and $ at its end.
func (st *catState) piece(w *bufio.Writer, piece []byte) {
	ended := piece[len(piece)-1] == '\n'
	body := piece
	if ended {
		body = piece[:len(piece)-1]
	}
	if !st.midLine {
		blank := ended && len(body) == 0
		if st.squeezed(blank) {
			return
		}
		st.writeNumber(w, blank)
	}
	st.buf = appendVisible(st.buf[:0], body, st.opts.tabs, st.opts.nonprint)
	_, _ = w.Write(st.buf)
	if ended && st.opts.ends {
		_ = w.WriteByte('$')
	}
	if ended {
		_ = w.WriteByte('\n')
	}
	st.midLine = !ended
}

// squeezed is whether -s drops this line: a blank one after a blank one.
func (st *catState) squeezed(blank bool) bool {
	drop := st.opts.squeeze && blank && st.prevBlank
	st.prevBlank = blank
	return drop
}

// writeNumber numbers the line starting now: every line with -n, the
// non-blank ones with -b (which wins over -n).
func (st *catState) writeNumber(w *bufio.Writer, blank bool) {
	if st.opts.nonblank && blank || !st.opts.nonblank && !st.opts.number {
		return
	}
	st.line++
	_, _ = w.WriteString(catNumber(st.line))
}
