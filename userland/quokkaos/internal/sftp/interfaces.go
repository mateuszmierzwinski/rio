// Package sftp is QuokkaOS's SFTP server (protocol version 3, the one
// OpenSSH's sftp and scp speak, with OpenSSH's posix-rename and fsync
// extensions), written in-house rather than imported. It serves one session
// over the SSH channel it is given, against a FileSystem port, with fixed
// limits on packet size, read size and open handles so a client cannot
// exhaust the board's memory.
package sftp

import (
	"io"
	"io/fs"
	"time"
)

// File is an open file or directory as the protocol uses it.
type File interface {
	io.ReaderAt
	io.WriterAt
	io.Closer
	Stat() (fs.FileInfo, error)
	Sync() error
	Truncate(size int64) error
	Chmod(mode fs.FileMode) error
}

// FileSystem is what the server needs from the machine's files; paths are
// absolute and already cleaned.
type FileSystem interface {
	OpenFile(path string, flag int, perm fs.FileMode) (File, error)
	Stat(path string) (fs.FileInfo, error)
	Lstat(path string) (fs.FileInfo, error)
	ReadDir(path string) ([]fs.FileInfo, error)
	Mkdir(path string, perm fs.FileMode) error
	Remove(path string) error
	Rename(from, to string) error
	Chmod(path string, mode fs.FileMode) error
	Chtimes(path string, atime, mtime time.Time) error
	Truncate(path string, size int64) error
	Readlink(path string) (string, error)
	Symlink(target, link string) error
}

// Logger records sessions and refusals (never file contents).
type Logger interface {
	Printf(format string, args ...any)
}

// requestHandler serves one packet type: it reads the request's fields after
// the id from r and returns the framed reply.
type requestHandler interface {
	handle(s *session, id uint32, r *reader) []byte
}
