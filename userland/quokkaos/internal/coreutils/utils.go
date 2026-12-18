package coreutils

import (
	"bufio"
	"errors"
	"io"
	"io/fs"
	"os"
	"strconv"
	"strings"
	"syscall"
	"time"
)

// Stdin is the operand naming standard input.
const Stdin = "-"

// Getenv is the value of key in env's environment, "" when unset.
func Getenv(env *Env, key string) string {
	for i := len(env.Environ) - 1; i >= 0; i-- {
		if k, v, ok := strings.Cut(env.Environ[i], "="); ok && k == key {
			return v
		}
	}
	return ""
}

// ForEachInput calls fn with each operand's contents in turn: standard
// input for "-" or for no operands at all, as cat and its kin read. A file
// that cannot be opened, or an error fn returns, is reported as
// "name: file: err" and the rest still run; the status is 1 if any failed.
func ForEachInput(env *Env, name string, files []string, fn func(r io.Reader, file string) error) int {
	if len(files) == 0 {
		files = []string{Stdin}
	}
	status := 0
	for _, f := range files {
		if err := withInput(env, f, fn); err != nil {
			status = ReportFile(env, name, f, cleanErr(err))
		}
	}
	return status
}

// withInput opens one operand (standard input for "-"), hands it to fn and
// closes it again.
func withInput(env *Env, file string, fn func(r io.Reader, file string) error) error {
	if file == Stdin {
		return fn(env.Stdin, file)
	}
	r, err := env.FS.Open(file)
	if err != nil {
		return err
	}
	defer func() { _ = r.Close() }()
	return fn(r, file)
}

// cleanErr is an error without its *fs.PathError or *os.LinkError wrapping, which would
// repeat the file name the caller already printed.
func cleanErr(err error) error {
	var pe *fs.PathError
	if errors.As(err, &pe) {
		return pe.Err
	}
	var le *os.LinkError
	if errors.As(err, &le) {
		return le.Err
	}
	return err
}

// CleanErr is cleanErr for the command packages.
func CleanErr(err error) error { return cleanErr(err) }

// EachLine calls fn with each line of r, without its newline; last is true
// for a final line that had none. Lines of any length are read whole.
func EachLine(r io.Reader, fn func(line string, last bool) error) error {
	br := bufio.NewReader(r)
	for {
		s, err := br.ReadString('\n')
		if len(s) > 0 {
			trimmed := strings.TrimSuffix(s, "\n")
			if ferr := fn(trimmed, trimmed == s); ferr != nil {
				return ferr
			}
		}
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
	}
}

// MetaOf is a file's ownership, identity and times from its Sys(): the
// real kernel's *syscall.Stat_t, or a *FileMeta (coretest's file system).
func MetaOf(fi fs.FileInfo) FileMeta {
	switch s := fi.Sys().(type) {
	case *FileMeta:
		return *s
	case *syscall.Stat_t:
		return FileMeta{UID: int(s.Uid), GID: int(s.Gid), Ino: s.Ino, Dev: s.Dev, Nlink: uint64(s.Nlink),
			Blocks: s.Blocks, Atime: time.Unix(s.Atim.Unix()), Ctime: time.Unix(s.Ctim.Unix())}
	}
	return FileMeta{Nlink: 1, Atime: fi.ModTime(), Ctime: fi.ModTime()}
}

// ParsePasswd reads /etc/passwd's lines (name:x:uid:gid:gecos:home:shell);
// malformed lines are skipped.
func ParsePasswd(data string) []User {
	var users []User
	for _, line := range strings.Split(data, "\n") {
		f := strings.Split(line, ":")
		if len(f) < 7 {
			continue
		}
		uid, err1 := strconv.Atoi(f[2])
		gid, err2 := strconv.Atoi(f[3])
		if err1 == nil && err2 == nil {
			users = append(users, User{Name: f[0], UID: uid, GID: gid, Home: f[5], Shell: f[6]})
		}
	}
	return users
}

// ParseGroup reads /etc/group's lines (name:x:gid:member,member).
func ParseGroup(data string) []Group {
	var groups []Group
	for _, line := range strings.Split(data, "\n") {
		f := strings.Split(line, ":")
		if len(f) < 4 {
			continue
		}
		gid, err := strconv.Atoi(f[2])
		if err != nil {
			continue
		}
		g := Group{Name: f[0], GID: gid}
		if f[3] != "" {
			g.Members = strings.Split(f[3], ",")
		}
		groups = append(groups, g)
	}
	return groups
}

// ReadFile is a whole file through env's file system.
func ReadFile(env *Env, name string) ([]byte, error) {
	r, err := env.FS.Open(name)
	if err != nil {
		return nil, err
	}
	defer func() { _ = r.Close() }()
	return io.ReadAll(r)
}

// Users is /etc/passwd's entries; none when it cannot be read.
func Users(env *Env) []User {
	data, err := ReadFile(env, "/etc/passwd")
	if err != nil {
		return nil
	}
	return ParsePasswd(string(data))
}

// Groups is /etc/group's entries; none when it cannot be read.
func Groups(env *Env) []Group {
	data, err := ReadFile(env, "/etc/group")
	if err != nil {
		return nil
	}
	return ParseGroup(string(data))
}

// UserName is uid's name, or the number itself when /etc/passwd has none.
func UserName(env *Env, uid int) string {
	for _, u := range Users(env) {
		if u.UID == uid {
			return u.Name
		}
	}
	return strconv.Itoa(uid)
}

// GroupName is gid's name, or the number itself.
func GroupName(env *Env, gid int) string {
	for _, g := range Groups(env) {
		if g.GID == gid {
			return g.Name
		}
	}
	return strconv.Itoa(gid)
}

// LookupUID is a user name's uid, or a number given as one.
func LookupUID(env *Env, name string) (int, error) {
	if n, err := strconv.Atoi(name); err == nil {
		return n, nil
	}
	for _, u := range Users(env) {
		if u.Name == name {
			return u.UID, nil
		}
	}
	return 0, ErrNotFound
}

// LookupGID is a group name's gid, or a number given as one.
func LookupGID(env *Env, name string) (int, error) {
	if n, err := strconv.Atoi(name); err == nil {
		return n, nil
	}
	for _, g := range Groups(env) {
		if g.Name == name {
			return g.GID, nil
		}
	}
	return 0, ErrNotFound
}
