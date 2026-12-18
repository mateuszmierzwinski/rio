package fsys

import (
	"strings"
	"unicode/utf8"
)

// maxNameBytes bounds a whole path; 255 per component, as XFS and FAT do.
const (
	maxNameBytes      = 4096
	maxComponentBytes = 255
)

// Clean turns a caller's name into the share-relative path the disk is
// asked for: "" for the share itself, otherwise components joined by "/".
//
// It refuses rather than repairs: a ".." component, a NUL, a backslash
// (a Windows client's separator, which would name a different file here),
// a control character, invalid UTF-8, an over-long component and the
// reserved area all answer ErrInvalidName. Refusing ".." outright — instead
// of resolving it — is the point: there is no arithmetic to get wrong.
func Clean(name string) (string, error) {
	if len(name) > maxNameBytes || !utf8.ValidString(name) {
		return "", ErrInvalidName
	}
	parts := make([]string, 0, 8)
	for _, c := range strings.Split(name, "/") {
		if c == "" || c == "." {
			continue
		}
		if !componentAllowed(c) {
			return "", ErrInvalidName
		}
		parts = append(parts, c)
	}
	return strings.Join(parts, "/"), nil
}

// componentAllowed reports whether one path component may reach the disk.
// The reserved name is refused in any case: FAT matches names regardless of it.
func componentAllowed(c string) bool {
	if c == ".." || len(c) > maxComponentBytes || strings.EqualFold(c, ReservedName) {
		return false
	}
	for _, r := range c {
		if r < 0x20 || r == 0x7f || r == '\\' {
			return false
		}
	}
	return true
}

// Parent is the directory holding a cleaned name ("" for a top-level entry).
func Parent(clean string) string {
	if i := strings.LastIndexByte(clean, '/'); i >= 0 {
		return clean[:i]
	}
	return ""
}

// Base is a cleaned name's last component ("/" for the share itself).
func Base(clean string) string {
	if clean == "" {
		return "/"
	}
	return clean[strings.LastIndexByte(clean, '/')+1:]
}

// Join appends a child to a cleaned directory name.
func Join(dir, child string) string {
	if dir == "" {
		return child
	}
	return dir + "/" + child
}

// stageKeyChars is everything a staged upload's key may contain.
const stageKeyChars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_"

// ValidStageKey reports whether a key may name a staged upload.
func ValidStageKey(key string) bool {
	if key == "" || len(key) > 64 {
		return false
	}
	return strings.Trim(key, stageKeyChars) == ""
}

// CanWrite reports whether a permission allows changes.
func CanWrite(p Perm) bool {
	return p >= PermWrite
}
