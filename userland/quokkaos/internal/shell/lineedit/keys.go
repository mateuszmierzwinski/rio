package lineedit

import (
	"bufio"
	"unicode/utf8"
)

// control maps the control bytes the editor acts on.
var control = map[byte]action{
	0x01: actHome, 0x02: actLeft, 0x03: actInterrupt, 0x04: actEOF, 0x05: actEnd, 0x06: actRight,
	0x08: actBackspace, 0x09: actTab, 0x0a: actEnter, 0x0b: actKillToEnd, 0x0c: actClear,
	0x0d: actEnter, 0x0e: actDown, 0x10: actUp, 0x15: actKillToStart, 0x17: actKillWord,
	0x7f: actBackspace,
}

// csiFinal maps the final byte of ESC [ … sequences without a number.
var csiFinal = map[byte]action{'A': actUp, 'B': actDown, 'C': actRight, 'D': actLeft, 'H': actHome, 'F': actEnd}

// csiTilde maps ESC [ n ~ sequences.
var csiTilde = map[string]action{"1": actHome, "7": actHome, "4": actEnd, "8": actEnd, "3": actDelete}

// readKey decodes one keystroke from r.
func readKey(r *bufio.Reader) (key, error) {
	b, err := r.ReadByte()
	if err != nil {
		return key{}, err
	}
	if b == 0x1b {
		return readEscape(r)
	}
	if a, ok := control[b]; ok {
		return key{action: a}, nil
	}
	if b < 0x20 {
		return key{action: actIgnore}, nil
	}
	return readRune(r, b)
}

// readRune completes a UTF-8 sequence that began with b.
func readRune(r *bufio.Reader, b byte) (key, error) {
	if b < utf8.RuneSelf {
		return key{action: actInsert, r: rune(b)}, nil
	}
	buf := []byte{b}
	for !utf8.FullRune(buf) && len(buf) < utf8.UTFMax {
		next, err := r.ReadByte()
		if err != nil {
			return key{}, err
		}
		buf = append(buf, next)
	}
	ru, _ := utf8.DecodeRune(buf)
	return key{action: actInsert, r: ru}, nil
}

// readEscape decodes ESC [ … and ESC O … (cursor keys in both modes).
func readEscape(r *bufio.Reader) (key, error) {
	b, err := r.ReadByte()
	if err != nil {
		return key{}, err
	}
	if b == 'O' {
		final, err := r.ReadByte()
		return key{action: lookup(csiFinal, final)}, err
	}
	if b != '[' {
		return key{action: actIgnore}, nil
	}
	return readCSI(r)
}

// readCSI reads the parameters and final byte of ESC [ ….
func readCSI(r *bufio.Reader) (key, error) {
	var params []byte
	for {
		b, err := r.ReadByte()
		if err != nil {
			return key{}, err
		}
		if b >= 0x40 && b <= 0x7e {
			if b == '~' {
				return key{action: lookup(csiTilde, string(params))}, nil
			}
			return key{action: lookup(csiFinal, b)}, nil
		}
		params = append(params, b)
	}
}

// lookup is m[k], or actIgnore for a sequence the editor does not use.
func lookup[K comparable](m map[K]action, k K) action {
	if a, ok := m[k]; ok {
		return a
	}
	return actIgnore
}
