package coreos

import (
	"context"
	"fmt"
	"os"
	"os/signal"
	"runtime"
	"syscall"
	"time"
	"unsafe"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rawterm"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// The device numbers ttyName recognises: pseudo-terminals, the virtual
// consoles and the console itself.
const (
	ptsMajor     = 136
	ttyMajor     = 4
	consoleMajor = 5
)

// system is the running machine.
type system struct{}

// NewSystem is the System of the running kernel.
func NewSystem() coreutils.System { return system{} }

// Uname is uname(2).
func (system) Uname() (coreutils.Uname, error) {
	var u syscall.Utsname
	if err := syscall.Uname(&u); err != nil {
		return coreutils.Uname{}, err
	}
	return coreutils.Uname{Sysname: cString(u.Sysname[:]), Nodename: cString(u.Nodename[:]), Release: cString(u.Release[:]),
		Version: cString(u.Version[:]), Machine: cString(u.Machine[:])}, nil
}

func (system) SetHostname(name string) error { return syscall.Sethostname([]byte(name)) }
func (system) Now() time.Time                { return time.Now() }

// SetTime sets CLOCK_REALTIME.
func (system) SetTime(t time.Time) error { return SetRealtime(t) }

// SetRealtime calls clock_settime(CLOCK_REALTIME): the standard library has
// no wrapper, and settimeofday is not what minikern implements. timesyncd
// sets the clock through it too.
func SetRealtime(t time.Time) error {
	ts := syscall.NsecToTimespec(t.UnixNano())
	_, _, errno := syscall.Syscall(syscall.SYS_CLOCK_SETTIME, 0, uintptr(unsafe.Pointer(&ts)), 0) // #nosec G103 -- the kernel reads ts for the duration of the call
	if errno != 0 {
		return errno
	}
	return nil
}

// IDs is the process's real and effective ids and its groups.
func (system) IDs() coreutils.IDs {
	groups, _ := syscall.Getgroups()
	return coreutils.IDs{UID: syscall.Getuid(), GID: syscall.Getgid(), EUID: syscall.Geteuid(), EGID: syscall.Getegid(),
		Groups: groups}
}

func (system) NumCPU() int { return runtime.NumCPU() }
func (system) Sync()       { syscall.Sync() }

// Sleep waits d or until ctx ends.
func (system) Sleep(ctx context.Context, d time.Duration) bool {
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-ctx.Done():
		return false
	case <-t.C:
		return true
	}
}

// TTYName is standard input's terminal: /proc/self/fd/0 where the kernel
// has it, else the name its device number gives.
func (system) TTYName() (string, error) {
	if !rawterm.IsTerminal(os.Stdin) {
		return "", syscall.ENOTTY
	}
	if name, err := os.Readlink("/proc/self/fd/0"); err == nil {
		return name, nil
	}
	var st syscall.Stat_t
	if err := syscall.Fstat(0, &st); err != nil {
		return "", err
	}
	return ttyName(uint64(st.Rdev)), nil // #nosec G115 -- a device number
}

// ttyName is a terminal's path from its device number.
func ttyName(rdev uint64) string {
	major, minor := (rdev>>8)&0xfff, (rdev&0xff)|((rdev>>12)&0xfff00)
	switch major {
	case ptsMajor:
		return fmt.Sprintf("/dev/pts/%d", minor)
	case ttyMajor:
		return fmt.Sprintf("/dev/tty%d", minor)
	case consoleMajor:
		return "/dev/console"
	}
	return "/dev/tty"
}

func (system) Kill(pid int, sig syscall.Signal) error { return syscall.Kill(pid, sig) }

// Exec is execve(2).
func (system) Exec(path string, argv []string, environ []string) error {
	return syscall.Exec(path, argv, environ) // #nosec G204 -- env, nohup: running the user's command is the purpose
}

// IgnoreHangup sets SIGHUP to SIG_IGN, which survives exec.
func (system) IgnoreHangup() { signal.Ignore(syscall.SIGHUP) }

// RedirectOutput opens path for appending, mode 0600, and puts it on
// descriptors 1 and 2, which survive exec. It uses dup3: riscv64 has no
// dup2. The descriptor opened is closed once copied.
func (system) RedirectOutput(path string) error {
	fd, err := syscall.Open(path, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_APPEND|syscall.O_CLOEXEC, 0o600)
	if err != nil {
		return &os.PathError{Op: "open", Path: path, Err: err}
	}
	defer func() { _ = syscall.Close(fd) }()
	for _, target := range []int{1, 2} {
		if err := syscall.Dup3(fd, target, 0); err != nil {
			return err
		}
	}
	return nil
}

// cString is a NUL-padded utsname field as text: int8 on some ports
// (amd64), uint8 on others (riscv64), where C's char is unsigned.
func cString[T int8 | uint8](b []T) string {
	out := make([]byte, 0, len(b))
	for _, c := range b {
		if c == 0 {
			break
		}
		out = append(out, byte(c)) // #nosec G115 -- the bytes of a C string
	}
	return string(out)
}
