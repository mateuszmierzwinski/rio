package areas

import (
	"encoding/hex"
	"strings"
)

// byPathMark keeps a member unmeasured (by path only, for development).
const byPathMark = "!bypath"

// hashMark is where a member's hash starts in a kernel policy line.
const hashMark = "@sha256:"

// isBlank reports whether a line carries no entry: empty, or a comment.
func isBlank(text string) bool {
	t := strings.TrimSpace(text)
	return t == "" || strings.HasPrefix(t, "#")
}

// isMember reports whether a word is a member (rw= or ro=).
func isMember(word string) bool {
	return strings.HasPrefix(word, "rw=") || strings.HasPrefix(word, "ro=")
}

// memberPath is the program's path in a member word, and whether it was
// marked to stay by path or already carries a hash.
func memberPath(word string) (path string, byPath, hashed bool) {
	path = word[3:]
	if strings.HasSuffix(path, byPathMark) {
		return strings.TrimSuffix(path, byPathMark), true, false
	}
	if i := strings.Index(path, hashMark); i >= 0 {
		return path[:i], false, true
	}
	return path, false, false
}

// withHash is a member word with its program's hash appended.
func withHash(word string, sum [32]byte) string {
	return word + hashMark + hex.EncodeToString(sum[:])
}

// entryKind is "area" or "drop" when the first word is one, else "".
func entryKind(words []string) string {
	if len(words) >= 2 && (words[0] == "area" || words[0] == "drop") {
		return words[0]
	}
	return ""
}
