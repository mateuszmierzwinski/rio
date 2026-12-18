package netos

import (
	"os"
	"path/filepath"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/netinfo"
)

// minikernProcs is where minikern lists processes, one directory each with
// a `name` and a `sockets` file; Linux has no such directory and answers
// through /proc/<pid>/fd links instead.
const minikernProcs = "ps/by-pid"

// SocketOwners is who holds each socket. On minikern it reads each
// process's ps/sockets list; on Linux each process's fd links, skipping a
// process whose descriptors may not be read (another user's), as netstat does.
func (s system) SocketOwners() (map[uint64]netinfo.Process, error) {
	if _, err := os.Stat(filepath.Join(s.proc, minikernProcs)); err == nil {
		return s.ownersFrom(filepath.Join(s.proc, minikernProcs), minikernInodes, "name")
	}
	return s.ownersFrom(s.proc, linuxInodes, "comm")
}

// ownersFrom walks the numeric directories under dir: inodesOf lists the
// sockets one holds, nameFile names it. The lowest pid wins a socket two
// processes share, as the first found is what netstat prints.
func (s system) ownersFrom(dir string, inodesOf func(string) []uint64, nameFile string) (map[uint64]netinfo.Process, error) {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, err
	}
	owners := map[uint64]netinfo.Process{}
	for _, e := range entries {
		pid, err := strconv.Atoi(e.Name())
		if err != nil {
			continue
		}
		pdir := filepath.Join(dir, e.Name())
		addOwner(owners, inodesOf(pdir), netinfo.Process{PID: pid, Name: readName(filepath.Join(pdir, nameFile))})
	}
	return owners, nil
}

// minikernInodes is a process's ps/sockets list.
func minikernInodes(pdir string) []uint64 {
	data, err := os.ReadFile(filepath.Join(pdir, "sockets")) // #nosec G304 -- a /proc path built from a pid
	if err != nil {
		return nil
	}
	return netinfo.ParseSocketList(data)
}

// linuxInodes is the sockets among a process's fd links.
func linuxInodes(pdir string) []uint64 {
	fds, err := os.ReadDir(filepath.Join(pdir, "fd"))
	if err != nil {
		return nil
	}
	var out []uint64
	for _, fd := range fds {
		link, err := os.Readlink(filepath.Join(pdir, "fd", fd.Name()))
		if ino, ok := netinfo.SocketLinkInode(link); err == nil && ok {
			out = append(out, ino)
		}
	}
	return out
}

// readName is a one-line name file, "?" when it cannot be read.
func readName(path string) string {
	data, err := os.ReadFile(path) // #nosec G304 -- a /proc path built from a pid
	if err != nil {
		return "?"
	}
	return strings.TrimSpace(string(data))
}

// addOwner records p for each inode nobody holds yet.
func addOwner(owners map[uint64]netinfo.Process, inodes []uint64, p netinfo.Process) {
	for _, ino := range inodes {
		if _, taken := owners[ino]; !taken {
			owners[ino] = p
		}
	}
}
