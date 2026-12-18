// Package fsys is the contract every protocol serves files through: a Tree is
// one share, confined to its directory, carrying the permission the caller
// was given. No protocol touches the operating system's filesystem itself —
// each is handed a Tree, so the escape checks live in one place
// (adapters/localfs) and every protocol inherits them.
//
// Names are slash-separated and relative to the share ("photos/2026/a.jpg");
// a leading slash is allowed and ignored. Every name passes Clean before it
// reaches the disk.
package fsys

import "io"

// Tree is one share as one caller may use it.
//
// A write operation on a read-only Tree answers ErrReadOnly without touching
// the disk. A name that would leave the share, or that names the reserved
// area, answers ErrInvalidName.
type Tree interface {
	// Perm is what the caller may do here.
	Perm() Perm
	// Stat describes one entry; "" or "/" is the share itself.
	Stat(name string) (Info, error)
	// List is a directory's entries, sorted by name, reserved entries left out.
	List(name string) ([]Info, error)
	// Open reads a file. ErrIsDir for a directory.
	Open(name string) (ReadFile, error)
	// Create writes a new version of a file. The bytes go to a temporary
	// file beside it; Close puts it in place (replacing any older file),
	// Abort throws it away. A reader never sees half a file.
	Create(name string) (WriteFile, error)
	// Append writes into the file itself from offset (at most its size; the
	// rest is cut off), creating it when offset is 0 and it does not exist.
	// FTP's REST+STOR and APPE resume through this.
	Append(name string, offset int64) (WriteFile, error)
	// Mkdir makes one directory; its parent must exist. ErrExists if taken.
	Mkdir(name string) error
	// MkdirAll makes a directory and any missing parents.
	MkdirAll(name string) error
	// Remove deletes a file or an empty directory. ErrNotEmpty otherwise.
	Remove(name string) error
	// RemoveAll deletes a file or a directory with everything in it.
	RemoveAll(name string) error
	// Rename moves an entry inside the share. A file replaces a file; a
	// directory never replaces anything (ErrExists).
	Rename(from, to string) error
	// Stage is a partial upload kept under key in the share's reserved area,
	// so it survives a dropped connection and a restart. The same key opens
	// the same partial file again. Keys are [A-Za-z0-9_-]{1,64}.
	Stage(key string) (Staged, error)
	// Usage is the free and total bytes of the volume the share is on.
	Usage() (free, total int64, err error)
}

// ReadFile is an open file being read. ReadAt and Seek make ranged reads
// (HTTP Range, FTP REST, S3 Range) possible without reading from the start.
type ReadFile interface {
	io.Reader
	io.ReaderAt
	io.Seeker
	io.Closer
	Stat() (Info, error)
}

// WriteFile is a file being written. Exactly one of Close and Abort ends it.
type WriteFile interface {
	io.Writer
	// Close commits what was written.
	Close() error
	// Abort discards it (Create) or stops where it is (Append).
	Abort() error
}

// Staged is a partial upload: written at offsets, possibly out of order,
// over several connections, then committed under a name or discarded.
type Staged interface {
	io.WriterAt
	io.ReaderAt
	// Size is how many bytes the staged file holds (its end, holes included).
	Size() (int64, error)
	// Truncate cuts the staged file to size (a chunk sent again starts over).
	Truncate(size int64) error
	// Commit moves the staged file into the share as name, replacing a file.
	Commit(name string) error
	// Discard deletes the staged file.
	Discard() error
	// Close releases the handle; the staged file stays for a later Stage.
	Close() error
}
