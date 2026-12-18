package service

import (
	"errors"
	"io/fs"
	"math"
	"strings"
	"syscall"
)

// errno maps a Go error onto the negated Linux errno the kernel expects.
// A path that os.Root refused for escaping it is EACCES, not EIO.
func errno(err error) int32 {
	var e syscall.Errno
	switch {
	case err == nil:
		return 0
	case errors.As(err, &e):
		return -int32(e)
	case errors.Is(err, fs.ErrNotExist):
		return -int32(syscall.ENOENT)
	case errors.Is(err, fs.ErrExist):
		return -int32(syscall.EEXIST)
	case errors.Is(err, fs.ErrPermission), strings.Contains(err.Error(), "escapes"):
		return -int32(syscall.EACCES)
	default:
		return -int32(syscall.EIO)
	}
}

// modeOf is a Linux st_mode for a Go FileMode.
func modeOf(m fs.FileMode) uint32 {
	perm := uint32(m.Perm())
	switch {
	case m.IsDir():
		return 0o040000 | perm
	case m&fs.ModeSymlink != 0:
		return 0o120000 | perm
	default:
		return 0o100000 | perm
	}
}

// clean turns a protocol path ("/a/b", "a/b", "/") into the Store's form
// ("a/b", "."). Escaping the root is the Store's to refuse.
func clean(p string) string {
	p = strings.Trim(p, "/")
	if p == "" {
		return "."
	}
	return p
}

// offsetOf is a request's uint64 offset as an int64, or false when it would
// turn negative.
func offsetOf(off uint64) (int64, bool) {
	if off > math.MaxInt64 {
		return 0, false
	}
	return int64(off), true
}

// withinFile reports whether a file ending at off+n stays inside max.
func withinFile(off int64, n int64, max int64) bool {
	return max <= 0 || (off <= max && n <= max-off)
}
