package lines

import (
	"bufio"
	"errors"
	"io"
	"unicode/utf8"
)

// readUnit is br's next character — its bytes and its rune — or its next
// byte with byteMode. A byte that is not UTF-8 is a unit of its own, kept
// as it was. The bytes are valid only until br is read again.
func readUnit(br *bufio.Reader, byteMode bool) ([]byte, rune, error) {
	p, err := br.Peek(utf8.UTFMax)
	if len(p) == 0 {
		return nil, 0, err
	}
	r, size := rune(p[0]), 1
	if !byteMode {
		r, size = utf8.DecodeRune(p)
	}
	_, _ = br.Discard(size)
	return p[:size], r, nil
}

// eachUnit calls fn with every character (byte, with byteMode) of r, so a
// line of any length streams through fold, expand and unexpand.
func eachUnit(r io.Reader, byteMode bool, fn func(unit []byte, r rune) error) error {
	br := bufio.NewReaderSize(r, bufSize)
	for {
		unit, ch, err := readUnit(br, byteMode)
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
		if err := fn(unit, ch); err != nil {
			return err
		}
	}
}
