package sshd

import (
	"io"
	"os"
	"os/exec"
	"strconv"
	"syscall"
	"time"

	"golang.org/x/sys/unix"
)

// drainGrace is how long output still in the terminal is relayed after the
// shell exits, before the master is closed (which hangs up anything the
// shell left running on it).
const drainGrace = time.Second

// RunOnTerminal starts the shell as a session leader whose controlling
// terminal is a new pseudo-terminal, relays t.IO to and from it, and returns
// the shell's exit status. Two goroutines serve it: one copies the client's
// input to the master and ends with that input or the master (the end of
// input is not a hang-up: `echo cmd | ssh -tt host` sends its line and then
// EOF); one applies window sizes and, if t.Hangup closes first, closes the
// master — SIGHUP to the session — and ends when the shell has exited.
func (r ExecRunner) RunOnTerminal(args, env []string, t TerminalSession) int {
	master, slave, err := openPTY(t.Size)
	if err != nil {
		_, _ = io.WriteString(t.IO, "sshd: no terminal: "+err.Error()+"\r\n")
		return 127
	}
	defer func() { _ = master.Close() }()
	cmd := r.command(args, env)
	cmd.Stdin, cmd.Stdout, cmd.Stderr = slave, slave, slave
	cmd.SysProcAttr = &syscall.SysProcAttr{Setsid: true, Setctty: true, Ctty: 0}
	err = cmd.Start()
	_ = slave.Close()
	if err != nil {
		_, _ = io.WriteString(t.IO, "sshd: "+err.Error()+"\r\n")
		return 127
	}
	done := make(chan struct{})
	go func() { _, _ = io.Copy(master, t.IO) }() // client input; ends with it or the master
	go serveTerminal(master, t, done)
	return relayUntilExit(cmd, master, t.IO, done)
}

// relayUntilExit copies the terminal's output to the client until the shell
// has exited and its output has drained (or drainGrace has passed).
func relayUntilExit(cmd *exec.Cmd, master *os.File, rw io.Writer, done chan struct{}) int {
	copied := make(chan struct{})
	go func() { // ends at EIO, once every holder of the slave has closed it
		_, _ = io.Copy(rw, master)
		close(copied)
	}()
	status := exitCode(cmd.Wait())
	close(done)
	select {
	case <-copied:
	case <-time.After(drainGrace):
	}
	return status
}

// command is the shell run for a session.
func (r ExecRunner) command(args, env []string) *exec.Cmd {
	cmd := exec.Command(r.Shell, args...) // #nosec G204 -- the configured system shell, run for an authenticated login
	cmd.Dir = r.Dir
	cmd.Env = append(append([]string{}, r.Env...), env...)
	return cmd
}

// serveTerminal applies window changes, and hangs the terminal up if the
// client goes, until the shell has exited (done).
func serveTerminal(master *os.File, t TerminalSession, done <-chan struct{}) {
	hangup := t.Hangup
	for {
		select {
		case size := <-t.Resize:
			_ = setSize(master, size)
		case <-hangup:
			_ = master.Close()
			hangup = nil
		case <-done:
			return
		}
	}
}

// openPTY makes a pair: the master through /dev/ptmx, unlocked and sized,
// and its slave. The ioctls go through SyscallConn so the master stays in
// the runtime poller (Fd() would make it blocking).
func openPTY(size WindowSize) (master, slave *os.File, err error) {
	master, err = os.OpenFile("/dev/ptmx", os.O_RDWR|syscall.O_NOCTTY, 0)
	if err != nil {
		return nil, nil, err
	}
	n, err := unlock(master)
	if err == nil {
		err = setSize(master, size)
	}
	if err == nil {
		slave, err = os.OpenFile("/dev/pts/"+strconv.FormatUint(uint64(n), 10), os.O_RDWR|syscall.O_NOCTTY, 0)
	}
	if err != nil {
		_ = master.Close()
		return nil, nil, err
	}
	return master, slave, nil
}

// unlock allows the slave to be opened and says its number.
func unlock(master *os.File) (uint32, error) {
	var n uint32
	err := control(master, func(fd int) error {
		if err := unix.IoctlSetPointerInt(fd, unix.TIOCSPTLCK, 0); err != nil {
			return err
		}
		var err error
		n, err = unix.IoctlGetUint32(fd, unix.TIOCGPTN)
		return err
	})
	return n, err
}

// setSize is TIOCSWINSZ on the master.
func setSize(master *os.File, size WindowSize) error {
	return control(master, func(fd int) error {
		return unix.IoctlSetWinsize(fd, unix.TIOCSWINSZ, &unix.Winsize{Row: size.Rows, Col: size.Cols})
	})
}

// control runs fn on f's descriptor without taking it out of the poller.
func control(f *os.File, fn func(fd int) error) error {
	conn, err := f.SyscallConn()
	if err != nil {
		return err
	}
	var inner error
	if err := conn.Control(func(fd uintptr) { inner = fn(int(fd)) }); err != nil { // #nosec G115 -- a descriptor
		return err
	}
	return inner
}
