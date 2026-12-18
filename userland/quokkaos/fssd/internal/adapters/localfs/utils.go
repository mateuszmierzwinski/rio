package localfs

import (
	"errors"
	"io"
	"io/fs"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
)

// infoOf is a stat result as a Tree describes it.
func infoOf(name string, st fs.FileInfo) fsys.Info {
	return fsys.Info{Name: name, Size: st.Size(), ModTime: st.ModTime(), Dir: st.IsDir()}
}

// splitClean is a cleaned name's components (none for the share itself).
func splitClean(clean string) []string {
	if clean == "" {
		return nil
	}
	return strings.Split(clean, "/")
}

// errnoMap is the operating system's answers as a Tree's.
var errnoMap = map[syscall.Errno]error{
	syscall.ENOENT:       fsys.ErrNotFound,
	syscall.EEXIST:       fsys.ErrExists,
	syscall.ENOTEMPTY:    fsys.ErrNotEmpty,
	syscall.ENOTDIR:      fsys.ErrNotDir,
	syscall.EISDIR:       fsys.ErrIsDir,
	syscall.ENOSPC:       fsys.ErrNoSpace,
	syscall.EDQUOT:       fsys.ErrNoSpace,
	syscall.EROFS:        fsys.ErrReadOnly,
	syscall.EACCES:       fsys.ErrReadOnly,
	syscall.EPERM:        fsys.ErrReadOnly,
	syscall.ELOOP:        fsys.ErrNotFound,
	syscall.ENAMETOOLONG: fsys.ErrInvalidName,
	syscall.EINVAL:       fsys.ErrInvalidName,
}

// mapErr turns an operating-system error into one of fsys's, so no protocol
// ever shows a caller a host path inside an error message.
func mapErr(err error) error {
	if err == nil || isFsysErr(err) {
		return err
	}
	var errno syscall.Errno
	if errors.As(err, &errno) {
		if m, ok := errnoMap[errno]; ok {
			return m
		}
	}
	if errors.Is(err, fs.ErrNotExist) {
		return fsys.ErrNotFound
	}
	return fsys.ErrIO
}

// mapErrKeepEOF is mapErr that lets io.EOF through, which a reader must see.
func mapErrKeepEOF(err error) error {
	if errors.Is(err, io.EOF) {
		return io.EOF
	}
	return mapErr(err)
}

func isFsysErr(err error) bool {
	for _, e := range []error{fsys.ErrNotFound, fsys.ErrExists, fsys.ErrReadOnly, fsys.ErrInvalidName,
		fsys.ErrIsDir, fsys.ErrNotDir, fsys.ErrNotEmpty, fsys.ErrNoSpace, fsys.ErrIO, fsys.ErrBadOffset} {
		if err == e {
			return true
		}
	}
	return false
}
