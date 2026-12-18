package lineedit

import "strings"

// commonPrefix is the longest prefix every string shares, in whole runes.
func commonPrefix(words []string) string {
	if len(words) == 0 {
		return ""
	}
	prefix := []rune(words[0])
	for _, w := range words[1:] {
		r := []rune(w)
		n := 0
		for n < len(prefix) && n < len(r) && prefix[n] == r[n] {
			n++
		}
		prefix = prefix[:n]
	}
	return string(prefix)
}

// lastLine is what follows the last newline of a prompt: the part a
// redraw rewrites.
func lastLine(prompt string) string {
	if i := strings.LastIndexByte(prompt, '\n'); i >= 0 {
		return prompt[i+1:]
	}
	return prompt
}

// displayName is a candidate as a listing shows it: its last element,
// "dir/" for a directory.
func displayName(cand string) string {
	trimmed := strings.TrimSuffix(cand, "/")
	if i := strings.LastIndexByte(trimmed, '/'); i >= 0 {
		return cand[i+1:]
	}
	return cand
}
