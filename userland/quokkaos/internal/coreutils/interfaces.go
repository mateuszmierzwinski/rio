// Package coreutils is the shared base of QuokkaOS's classic Unix commands
// (the coreutils set, grep and sed), installed as one multi-call binary,
// /bin/coreutils, with a link per command as busybox is.
//
// A command is a Tool: a stateless struct whose Run reads its arguments with
// internal/getopt and does all its I/O through the Env it is handed — the
// three standard streams, the file system (FS) and the machine (System).
// Both are ports, so every command is tested on an in-memory file system and
// a fake machine (package coretest); internal/adapters/coreos is the real
// implementation. The commands themselves live in packages by domain
// (coreutils/text, coreutils/files, coreutils/sysinfo, grep, sed), each
// exporting Tools() map[string]Tool; cmd/coreutils joins the maps.
package coreutils

import (
	"context"
	"io"
	"io/fs"
	"syscall"
	"time"
)

// Tool is one command.
type Tool interface {
	// Run executes the command with its arguments (without its name) and
	// returns its exit status.
	Run(ctx context.Context, env *Env, args []string) int
}

// FS is the file system as the commands use it, with os's semantics: paths
// relative to the working directory, errors as *fs.PathError wrapping the
// errno, fs.FileInfo whose Sys() MetaOf understands.
type FS interface {
	Open(name string) (io.ReadCloser, error)
	// OpenFile opens with os.OpenFile's flags (O_WRONLY|O_CREATE|O_TRUNC …).
	OpenFile(name string, flag int, perm fs.FileMode) (io.ReadWriteCloser, error)
	Stat(name string) (fs.FileInfo, error)
	Lstat(name string) (fs.FileInfo, error)
	ReadDir(name string) ([]fs.DirEntry, error)
	Mkdir(name string, perm fs.FileMode) error
	Remove(name string) error
	Rename(oldpath, newpath string) error
	Symlink(target, name string) error
	Link(oldpath, newpath string) error
	Readlink(name string) (string, error)
	Chmod(name string, mode fs.FileMode) error
	// Chown follows a link at name; Lchown changes the link itself.
	Chown(name string, uid, gid int) error
	Lchown(name string, uid, gid int) error
	Chtimes(name string, atime, mtime time.Time) error
	Getwd() (string, error)
	// Statfs is the free and total space of the file system holding path.
	Statfs(path string) (FSStats, error)
}

// System is the machine: its name, its clock, who is running, its CPUs.
type System interface {
	Uname() (Uname, error)
	// SetHostname changes the machine's name (root only).
	SetHostname(name string) error
	Now() time.Time
	// SetTime sets the wall clock (root only).
	SetTime(t time.Time) error
	IDs() IDs
	NumCPU() int
	Sync()
	// Sleep waits d, or until ctx ends; it reports whether d passed.
	Sleep(ctx context.Context, d time.Duration) bool
	// TTYName is the terminal on standard input; an error when it is none.
	TTYName() (string, error)
	Kill(pid int, sig syscall.Signal) error
	// Exec replaces this process with the program at path (execve); it
	// returns only on failure. (The fake records the call and returns nil.)
	Exec(path string, argv []string, environ []string) error
	// IgnoreHangup makes SIGHUP ignored, which a program exec'd after keeps.
	IgnoreHangup()
	// RedirectOutput opens path for appending (O_WRONLY|O_CREATE|O_APPEND,
	// mode 0600) and makes it this process's standard output and standard
	// error, which a program exec'd after keeps: nohup's nohup.out.
	RedirectOutput(path string) error
}
