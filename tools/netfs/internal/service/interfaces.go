package service

import (
	"io/fs"

	pb "mattmierzwinski.com/rio/tools/netfs/proto/netfspb"
)

// Store is the exported tree. Every path is relative to its root and must
// never escape it; the adapter enforces that, not the caller.
type Store interface {
	Stat(path string) (fs.FileInfo, error)
	ReadAt(path string, off int64, n int) ([]byte, error)
	List(path string) ([]fs.DirEntry, error)
	WriteAt(path string, off int64, data []byte) (int, error)
	MkdirAll(path string) error
	Remove(path string) error
	Truncate(path string, size int64) error
	Rename(from, to string) error
	Readlink(path string) (string, error)
	Chmod(path string, mode fs.FileMode) error
}

// Handler answers one operation under the service's policy.
type Handler interface {
	Handle(s Store, p Policy, req *pb.Request) *pb.Response
}

// Answerer is what a transport needs from the service.
type Answerer interface {
	Answer(req *pb.Request) *pb.Response
}
