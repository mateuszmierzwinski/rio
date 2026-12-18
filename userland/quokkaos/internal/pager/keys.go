package pager

import (
	"bufio"
	"io"
	"unicode/utf8"
)

// csiFinal maps ESC [ x and ESC O x.
var csiFinal = map[byte]rune{'A': keyUp, 'B': keyDown, 'H': keyHome, 'F': keyEnd}

// csiTilde maps ESC [ n ~.
var csiTilde = map[string]rune{
	"1": keyHome, "7": keyHome, "4": keyEnd, "8": keyEnd, "5": keyPageUp, "6": keyPageDown,
}

// readKeys decodes keystrokes from term onto the channel it returns. The
// goroutine ends, closing the channel, when term's input ends or fails;
// nothing waits for it, because the pager returns from Run while it may
// still be blocked reading the next key.
func readKeys(term io.Reader) <-chan rune {
	keys := make(chan rune)
	go func() {
		defer close(keys)
		r := bufio.NewReader(term)
		for {
			k, err := readKey(r)
			if err != nil {
				return
			}
			keys <- k
		}
	}()
	return keys
}

// readKey decodes one keystroke: a character, or one of the key constants
// for an escape sequence.
func readKey(r *bufio.Reader) (rune, error) {
	b, err := r.ReadByte()
	if err != nil {
		return 0, err
	}
	switch {
	case b == byte(escape):
		return readEscape(r)
	case b < utf8.RuneSelf:
		return rune(b), nil
	}
	return readRune(r, b)
}

// readRune completes a UTF-8 sequence that began with b.
func readRune(r *bufio.Reader, b byte) (rune, error) {
	buf := []byte{b}
	for !utf8.FullRune(buf) && len(buf) < utf8.UTFMax {
		next, err := r.ReadByte()
		if err != nil {
			return 0, err
		}
		buf = append(buf, next)
	}
	ru, _ := utf8.DecodeRune(buf)
	return ru, nil
}

// readEscape decodes the cursor keys; any other escape sequence is
// ignored, and ESC on its own (with nothing waiting behind it) is ESC.
func readEscape(r *bufio.Reader) (rune, error) {
	if r.Buffered() == 0 {
		return escape, nil
	}
	b, err := r.ReadByte()
	if err != nil {
		return 0, err
	}
	switch b {
	case 'O':
		final, err := r.ReadByte()
		return lookup(csiFinal, final), err
	case '[':
		return readCSI(r)
	}
	return keyIgnore, nil
}

// readCSI reads ESC [ parameters and the final byte.
func readCSI(r *bufio.Reader) (rune, error) {
	var params []byte
	for {
		b, err := r.ReadByte()
		if err != nil {
			return 0, err
		}
		if b >= 0x40 && b <= 0x7e {
			if b == '~' {
				return lookup(csiTilde, string(params)), nil
			}
			return lookup(csiFinal, b), nil
		}
		params = append(params, b)
	}
}

// lookup is m[k], or keyIgnore.
func lookup[K comparable](m map[K]rune, k K) rune {
	if v, ok := m[k]; ok {
		return v
	}
	return keyIgnore
}
