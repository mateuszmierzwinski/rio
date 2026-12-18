package fsys

import "time"

// Perm is what a caller may do in a share. Write includes read.
type Perm uint8

// The permissions, weakest first so a comparison reads as "at least".
const (
	PermNone Perm = iota
	PermRead
	PermWrite
)

// Info describes one entry of a share.
type Info struct {
	// Name is the entry's own name, not its path ("a.jpg"); "/" for a share's root.
	Name    string
	Size    int64
	ModTime time.Time
	Dir     bool
}

// ReservedName is the share's own area (partial uploads). It is hidden from
// every listing and no caller may name it.
const ReservedName = ".fssd"
