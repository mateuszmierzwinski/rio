package lines

import (
	"bufio"
	"errors"
	"io"
)

// copyFirstLines writes br's first n lines to w, a buffer-sized piece at
// a time however long a line is, and reads no further.
func copyFirstLines(w io.Writer, br *bufio.Reader, n int64) error {
	for n > 0 {
		piece, err := br.ReadSlice('\n')
		if _, werr := w.Write(piece); werr != nil {
			return werr
		}
		if len(piece) > 0 && piece[len(piece)-1] == '\n' {
			n--
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil && !errors.Is(err, bufio.ErrBufferFull) {
			return err
		}
	}
	return nil
}

// copyFirstBytes writes r's first n bytes to w.
func copyFirstBytes(w io.Writer, r io.Reader, n int64) error {
	_, err := io.CopyN(w, r, n)
	if errors.Is(err, io.EOF) {
		return nil
	}
	return err
}

// copyFromLine writes r from its n-th line on (tail -n +N; +0 is +1).
func copyFromLine(w io.Writer, r io.Reader, n int64) error {
	br := bufio.NewReaderSize(r, bufSize)
	if err := copyFirstLines(io.Discard, br, n-1); err != nil {
		return err
	}
	_, err := io.Copy(w, br)
	return err
}

// copyFromByte writes r from its n-th byte on (tail -c +N; +0 is +1).
func copyFromByte(w io.Writer, r io.Reader, n int64) error {
	if err := copyFirstBytes(io.Discard, r, n-1); err != nil {
		return err
	}
	_, err := io.Copy(w, r)
	return err
}

// eachChunk calls fn with r's contents a buffer at a time.
func eachChunk(r io.Reader, fn func(p []byte) error) error {
	buf := make([]byte, bufSize)
	for {
		n, err := r.Read(buf)
		if n > 0 {
			if ferr := fn(buf[:n]); ferr != nil {
				return ferr
			}
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
	}
}

// eachRawLine calls fn with each line of r, its newline kept, in a slice
// of its own that fn may keep.
func eachRawLine(r io.Reader, fn func(line []byte) error) error {
	br := bufio.NewReaderSize(r, bufSize)
	for {
		line, err := br.ReadBytes('\n')
		if len(line) > 0 {
			if ferr := fn(line); ferr != nil {
				return ferr
			}
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
	}
}

// copyAllButLastBytes writes all of r but its last n bytes (head -c -N),
// holding no more than about 2n bytes.
func copyAllButLastBytes(w io.Writer, r io.Reader, n int64) error {
	win := &byteWindow{keep: n}
	if err := eachChunk(r, func(p []byte) error { return win.add(p, w) }); err != nil {
		return err
	}
	return win.spill(w)
}

// copyLastBytes writes r's last n bytes (tail -c N).
func copyLastBytes(w io.Writer, r io.Reader, n int64) error {
	win := &byteWindow{keep: n}
	if err := eachChunk(r, func(p []byte) error { return win.add(p, io.Discard) }); err != nil {
		return err
	}
	_ = win.spill(io.Discard)
	_, err := w.Write(win.buf)
	return err
}

// copyAllButLastLines writes all of r but its last n lines (head -n -N),
// holding n lines.
func copyAllButLastLines(w io.Writer, r io.Reader, n int64) error {
	ring := &lineRing{max: n}
	return eachRawLine(r, func(line []byte) error {
		if old, full := ring.push(line); full {
			_, err := w.Write(old)
			return err
		}
		return nil
	})
}

// copyLastLines writes r's last n lines (tail -n N), holding n lines.
func copyLastLines(w io.Writer, r io.Reader, n int64) error {
	ring := &lineRing{max: n}
	if err := eachRawLine(r, func(line []byte) error { ring.push(line); return nil }); err != nil {
		return err
	}
	return ring.writeTo(w)
}

// add appends p to the window, spilling what falls out of it to w once
// that is at least as large as the window (or a buffer), so each byte is
// moved a bounded number of times.
func (b *byteWindow) add(p []byte, w io.Writer) error {
	b.buf = append(b.buf, p...)
	if int64(len(b.buf))-b.keep < max(b.keep, bufSize) {
		return nil
	}
	return b.spill(w)
}

// spill writes to w everything before the window's last keep bytes.
func (b *byteWindow) spill(w io.Writer) error {
	excess := int64(len(b.buf)) - b.keep
	if excess <= 0 {
		return nil
	}
	_, err := w.Write(b.buf[:excess])
	b.buf = append(b.buf[:0], b.buf[excess:]...)
	return err
}

// push adds line to the ring; once it holds max lines it returns the
// oldest, which falls out (at once when max is 0).
func (q *lineRing) push(line []byte) ([]byte, bool) {
	if q.max == 0 {
		return line, true
	}
	if int64(len(q.lines)) < q.max {
		q.lines = append(q.lines, line)
		return nil, false
	}
	old := q.lines[q.head]
	q.lines[q.head] = line
	q.head = (q.head + 1) % len(q.lines)
	return old, true
}

// writeTo writes the ring's lines to w, oldest first.
func (q *lineRing) writeTo(w io.Writer) error {
	for i := range q.lines {
		if _, err := w.Write(q.lines[(q.head+i)%len(q.lines)]); err != nil {
			return err
		}
	}
	return nil
}

// Read reads r, counting the bytes.
func (c *countingReader) Read(p []byte) (int, error) {
	n, err := c.r.Read(p)
	c.n += int64(n)
	return n, err
}
