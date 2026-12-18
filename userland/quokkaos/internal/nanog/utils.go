package nanog

import (
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/termtext"
)

// indexRunes is the first index at or after start where term occurs in s,
// -1 when it does not.
func indexRunes(s, term []rune, start int) int {
	for i := max(start, 0); i+len(term) <= len(s); i++ {
		if string(s[i:i+len(term)]) == string(term) {
			return i
		}
	}
	return -1
}

// screenCol is the column the rune at index i of line starts at.
func screenCol(line []rune, i int) int {
	col := 0
	for _, r := range line[:min(i, len(line))] {
		col += termtext.RuneWidth(r, col)
	}
	return col
}

// percent is part of whole as a whole percentage (100 for an empty whole).
func percent(part, whole int) int {
	if whole <= 0 {
		return 100
	}
	return part * 100 / whole
}

// itoa is strconv.Itoa, short for the status lines.
func itoa(n int) string { return strconv.Itoa(n) }
