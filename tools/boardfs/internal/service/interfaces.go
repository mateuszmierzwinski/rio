package service

import "io"

// Files is everything the service needs from a filesystem.
//
// It is an interface for the usual reason and one specific one: the board's
// kernel does not implement every syscall Go's `os` package reaches for, so
// the adapter behind this will grow quirks, and the service's own logic has
// to stay testable against a fake that has none.
type Files interface {
	List(path string) ([]Entry, error)
	Stat(path string) (Info, error)
	Open(path string) (io.ReadCloser, error)
	Create(path string) (io.WriteCloser, error)
	Mkdir(path string) error
	Remove(path string) error
}

// Clock is the uptime PING reports, injected so a test does not have to
// wait for one.
type Clock interface {
	UptimeNanos() int64
}

// Entry is one name in a directory.
type Entry struct {
	Name  string
	IsDir bool
	Size  int64
}

// Info is what STAT answers with. The digest is here so that a client can
// decide whether a PUT is needed before sending any bytes, which is the one
// piece of rsync worth keeping.
type Info struct {
	Size   int64
	Mode   uint32
	IsDir  bool
	Digest string
}
