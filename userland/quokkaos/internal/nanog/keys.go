package nanog

import (
	"bufio"
	"unicode/utf8"
)

// controlKeys are nano's control keys and the editing bytes.
var controlKeys = map[byte]action{
	0x03: actCancel, 0x07: actHelp, 0x08: actBackspace, 0x09: actTab, 0x0a: actEnter,
	0x0b: actCut, 0x0d: actEnter, 0x0f: actSave, 0x15: actPaste, 0x16: actPageDown,
	0x17: actSearch, 0x18: actExit, 0x19: actPageUp, 0x01: actHome, 0x05: actEnd,
	0x02: actLeft, 0x06: actRight, 0x10: actUp, 0x0e: actDown, 0x7f: actBackspace,
}

// csiFinal maps ESC [ x and ESC O x.
var csiFinal = map[byte]action{'A': actUp, 'B': actDown, 'C': actRight, 'D': actLeft, 'H': actHome, 'F': actEnd}

// csiTilde maps ESC [ n ~.
var csiTilde = map[string]action{
	"1": actHome, "7": actHome, "4": actEnd, "8": actEnd, "3": actDelete, "5": actPageUp, "6": actPageDown,
}

// readKey decodes one keystroke.
func readKey(r *bufio.Reader) (key, error) {
	b, err := r.ReadByte()
	if err != nil {
		return key{}, err
	}
	if b == 0x1b {
		return readEscape(r)
	}
	if a, ok := controlKeys[b]; ok {
		return key{action: a}, nil
	}
	if b < 0x20 {
		return key{action: actIgnore}, nil
	}
	return readRune(r, b)
}

// readRune completes a UTF-8 sequence that began with b.
func readRune(r *bufio.Reader, b byte) (key, error) {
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

// readEscape decodes cursor and editing keys; anything else is ignored.
func readEscape(r *bufio.Reader) (key, error) {
	b, err := r.ReadByte()
	if err != nil {
		return key{}, err
	}
	switch b {
	case 'O':
		final, err := r.ReadByte()
		return key{action: lookup(csiFinal, final)}, err
	case '[':
		return readCSI(r)
	}
	return key{action: actIgnore}, nil
}

// readCSI reads ESC [ parameters and the final byte.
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

// lookup is m[k], or actIgnore.
func lookup[K comparable](m map[K]action, k K) action {
	if a, ok := m[k]; ok {
		return a
	}
	return actIgnore
}
