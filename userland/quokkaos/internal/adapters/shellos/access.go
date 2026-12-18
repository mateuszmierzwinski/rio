package shellos

import (
	"os"
	"syscall"
)

// access is access(2) worked out from the file's mode, owner and group,
// because the board's kernel has no faccessat. Root may read and write
// anything and execute anything with an execute bit (or a directory).
func access(path string, mode uint32) bool {
	fi, err := os.Stat(path)
	if err != nil {
		return false
	}
	st, ok := fi.Sys().(*syscall.Stat_t)
	if !ok {
		return false
	}
	perm := uint32(fi.Mode().Perm())
	if os.Geteuid() == 0 {
		return mode&1 == 0 || perm&0o111 != 0 || fi.IsDir()
	}
	return (perm>>permShift(st))&mode == mode
}

// permShift is where the caller's permission bits are: owner, group or other.
func permShift(st *syscall.Stat_t) uint32 {
	switch {
	case int64(st.Uid) == int64(os.Geteuid()):
		return 6
	case inGroup(st.Gid):
		return 3
	}
	return 0
}

// inGroup reports whether the caller is in group gid.
func inGroup(gid uint32) bool {
	if int64(gid) == int64(os.Getegid()) {
		return true
	}
	groups, _ := os.Getgroups()
	for _, g := range groups {
		if int64(g) == int64(gid) {
			return true
		}
	}
	return false
}
