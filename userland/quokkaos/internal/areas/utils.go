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

// memberRoles are the words a member starts with: an area's rw= and ro=, a
// port's owner= and send= (plan X1.3).
var memberRoles = []string{"rw=", "ro=", "owner=", "send="}

// memberRole is the role prefix a word starts with ("rw=" …), or "".
func memberRole(word string) string {
	for _, r := range memberRoles {
		if strings.HasPrefix(word, r) {
			return r
		}
	}
	return ""
}

// isMember reports whether a word is a member (rw=, ro=, owner= or send=).
func isMember(word string) bool {
	return memberRole(word) != ""
}

// memberPath is the program's path in a member word, and whether it was
// marked to stay by path or already carries a hash.
func memberPath(word string) (path string, byPath, hashed bool) {
	path = word[len(memberRole(word)):]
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

// entryKind is "area", "port" or "drop" when the first word is one, else "".
func entryKind(words []string) string {
	if len(words) >= 2 && (words[0] == "area" || words[0] == "port" || words[0] == "drop") {
		return words[0]
	}
	return ""
}
