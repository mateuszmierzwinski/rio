package proc

import (
	"fmt"
	"os/exec"
	"os/user"
	"strconv"
	"strings"
	"syscall"
)

// Credential is the identity a process started as `spec` runs with: the
// user's uid and primary gid, or `user:group` for another group. The
// supplementary groups are cleared (an empty list, which makes the runtime
// call setgroups(0)), so a process started by root keeps none of root's
// groups. An unknown user or group is an error, never a fallback to root.
func Credential(spec string) (*syscall.Credential, error) {
	name, group, _ := strings.Cut(spec, ":")
	uid, gid, err := lookupUser(name)
	if err != nil {
		return nil, err
	}
	if group != "" {
		if gid, err = lookupGroup(group); err != nil {
			return nil, err
		}
	}
	return &syscall.Credential{Uid: uid, Gid: gid, Groups: []uint32{}}, nil
}

// lookupUser is a user's uid and primary gid, by name or number.
func lookupUser(name string) (uint32, uint32, error) {
	u, err := user.Lookup(name)
	if err != nil {
		u, err = user.LookupId(name)
	}
	if err != nil {
		return 0, 0, fmt.Errorf("user %q: %w", name, err)
	}
	uid, err1 := strconv.ParseUint(u.Uid, 10, 32)
	gid, err2 := strconv.ParseUint(u.Gid, 10, 32)
	if err1 != nil || err2 != nil {
		return 0, 0, fmt.Errorf("user %q: unreadable ids", name)
	}
	return uint32(uid), uint32(gid), nil
}

// lookupGroup is a group's gid, by name or number.
func lookupGroup(name string) (uint32, error) {
	g, err := user.LookupGroup(name)
	if err != nil {
		g, err = user.LookupGroupId(name)
	}
	if err != nil {
		return 0, fmt.Errorf("group %q: %w", name, err)
	}
	gid, err := strconv.ParseUint(g.Gid, 10, 32)
	if err != nil {
		return 0, fmt.Errorf("group %q: unreadable id", name)
	}
	return uint32(gid), nil
}

// applyUser makes cmd run as user ("" leaves it alone). An unknown user is
// an error: never run as root a service meant to run as someone else.
func applyUser(cmd *exec.Cmd, user string) error {
	if user == "" {
		return nil
	}
	cred, err := Credential(user)
	if err != nil {
		return err
	}
	cmd.SysProcAttr.Credential = cred
	return nil
}
