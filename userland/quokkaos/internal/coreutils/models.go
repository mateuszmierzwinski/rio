package coreutils

import (
	"io"
	"time"
)

// Env is what a command runs with. Environ is KEY=value, as os.Environ.
type Env struct {
	Stdin   io.Reader
	Stdout  io.Writer
	Stderr  io.Writer
	Environ []string
	FS      FS
	Sys     System
}

// Uname is uname(2)'s answer.
type Uname struct {
	Sysname, Nodename, Release, Version, Machine string
}

// IDs is who the process runs as.
type IDs struct {
	UID, GID, EUID, EGID int
	Groups               []int
}

// FSStats is statfs(2)'s sizes, in bytes, and the file counts.
type FSStats struct {
	Total, Free, Avail uint64
	Files, FilesFree   uint64
	BlockSize          int64
}

// FileMeta is what fs.FileInfo does not carry: ownership, identity, link
// count, blocks and the other two times. MetaOf reads it from Sys().
type FileMeta struct {
	UID, GID     int
	Ino, Dev     uint64
	Nlink        uint64
	Blocks       int64 // 512-byte blocks
	Atime, Ctime time.Time
}

// User is one /etc/passwd entry.
type User struct {
	Name     string
	UID, GID int
	Home     string
	Shell    string
}

// Group is one /etc/group entry.
type Group struct {
	Name    string
	GID     int
	Members []string
}
