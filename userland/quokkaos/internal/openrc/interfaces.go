package openrc

import "io/fs"

// StateStore is where services' states and stored values live (OpenRC's
// /run/openrc). internal/adapters/rcstate keeps it in a directory.
type StateStore interface {
	// Mark puts a service in a state; Stopped clears every state.
	Mark(name string, st State) error
	// StateOf is a service's state, Stopped when it has none.
	StateOf(name string) State
	// SetValue and Value are service_set_value and service_get_value.
	SetValue(name, key, value string) error
	Value(name, key string) (string, bool)
	// List is the services in a state, sorted.
	List(st State) []string
}

// PathOps are the file operations checkpath makes. None of them follows a
// symbolic link at the path it is given.
type PathOps interface {
	// Lstat describes the path itself; ParentOwner is the uid owning the
	// directory that holds it.
	Lstat(path string) (fs.FileInfo, error)
	ParentOwner(path string) (int, error)
	Mkdir(path string, mode fs.FileMode) error
	CreateFile(path string, mode fs.FileMode, truncate bool) error
	Mkfifo(path string, mode fs.FileMode) error
	EmptyDir(path string) error
	Chmod(path string, mode fs.FileMode) error
	Chown(path string, uid, gid int) error
	Owner(spec string) (int, int, error)
	Writable(path string) bool
	Euid() int
}
