package main

import (
	"bufio"
	"net"
	"os"
	"path"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
)

// runlevelOf says whether a service was enabled in the runlevel being run.
func runlevelOf(enabled []string) func(string) string {
	set := map[string]bool{}
	for _, name := range enabled {
		set[name] = true
	}
	return func(name string) string {
		if set[name] {
			return *level
		}
		return "-"
	}
}

// serve answers rc over the control socket.
//
// **A stale socket is removed first.** init is PID 1, so a reboot that did
// not get to unlink it leaves a file nothing is listening on, and a bind
// that failed over it would leave the machine with no way to be managed.
// controller answers control requests: the TOML supervisor, or boot.
type controller interface {
	Handle(req control.Request, runlevelOf func(string) string) control.Response
}

func serve(sup controller, enabled []string, logf func(string, ...any)) {
	if err := os.MkdirAll(path.Dir(*sock), 0o755); err != nil {
		logf("init: %s: %v", path.Dir(*sock), err)
		return
	}
	_ = os.Remove(*sock)
	listener, err := net.Listen("unix", *sock)
	if err != nil {
		logf("init: the control socket could not be opened: %v; rc will not work", err)
		return
	}
	logf("init: listening on %s", *sock)
	for {
		conn, err := listener.Accept()
		if err != nil {
			logf("init: accept: %v", err)
			time.Sleep(time.Second) // never spin on a broken listener
			continue
		}
		go answer(sup, enabled, conn, logf)
	}
}

// answer handles one connection, and cannot take init down.
//
// **The recover is load-bearing.** A malformed request that panicked a
// handler would otherwise kill PID 1, and a kernel whose PID 1 dies panics.
// Anything that can open this socket could then halt the machine.
func answer(sup controller, enabled []string, conn net.Conn, logf func(string, ...any)) {
	defer func() {
		if r := recover(); r != nil {
			logf("init: a control request panicked and was contained: %v", r)
		}
		_ = conn.Close()
	}()
	req, err := control.DecodeRequest(bufio.NewReader(conn))
	if err != nil {
		_ = control.EncodeResponse(conn, control.Response{Error: err.Error()})
		return
	}
	resp := sup.Handle(req, runlevelOf(enabled))
	if err := control.EncodeResponse(conn, resp); err != nil {
		logf("init: answering %s: %v", req.Op, err)
	}
}

// supervise is init's final loop: reap orphans and never exit.
//
// **Orphan reaping is PID 1's other duty.** A process whose parent died is
// reparented here and nothing in the supervisor is waiting for it, so
// without this it becomes a zombie that never goes away. The interval is a
// second because a zombie costs a process slot and nothing else — there is
// no urgency, and a tighter loop would spend the board's processor on
// nothing.
func supervise(logf func(string, ...any), reaped func() int) {
	/* **No reaping here any more.** This loop used to call wait4(-1) every
	 * second, which is exactly what PID 1 must do and exactly what it must
	 * not do twice: it consumed the exits that services' own waits were
	 * waiting for. The single reaper does all of it now and counts the ones
	 * nobody claimed, which is what an orphan is. This loop reports that
	 * count and otherwise keeps init alive, which is its real job. */
	last := 0
	for {
		time.Sleep(time.Second)
		if n := reaped(); n > last {
			logf("init: collected %d orphan%s", n-last, plural(n-last))
			last = n
		}
	}
}

func plural(n int) string {
	if n == 1 {
		return ""
	}
	return "s"
}
