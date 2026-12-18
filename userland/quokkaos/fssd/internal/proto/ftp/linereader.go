package ftp

import "bufio"

// lineReader reads control lines of at most max bytes. A partial line
// survives a read timeout, so the control loop can re-arm its deadline while
// a transfer runs without losing what the client already sent.
type lineReader struct {
	r   *bufio.Reader
	buf []byte
	max int
}

// newLineReader reads lines from r.
func newLineReader(r *bufio.Reader, max int) *lineReader {
	return &lineReader{r: r, buf: make([]byte, 0, 256), max: max}
}

// readLine is the next line without its LF. The slice is valid until the
// next call; wipe clears it. More than max bytes before the LF is
// errLineTooLong (the memory a line may use is bounded here).
func (l *lineReader) readLine() ([]byte, error) {
	for {
		b, err := l.r.ReadByte()
		if err != nil {
			return nil, err
		}
		if b == '\n' {
			line := l.buf
			l.buf = l.buf[:0]
			return line, nil
		}
		if len(l.buf) >= l.max {
			return nil, errLineTooLong
		}
		l.buf = append(l.buf, b)
	}
}

// wipe zeroes the line buffer, so a PASS argument does not linger in it
// (Rule 22, best effort).
func (l *lineReader) wipe() {
	clear(l.buf[:cap(l.buf)])
}
