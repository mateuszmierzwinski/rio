package main

import (
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"testing"
	"time"
)

// binary is the built supervise-daemon in the test's runfiles.
func binary(t *testing.T) string {
	matches, _ := filepath.Glob("supervise-daemon_/supervise-daemon")
	if len(matches) == 0 {
		matches, _ = filepath.Glob(filepath.Join(os.Getenv("RUNFILES_DIR"), "_main/userland/quokkaos/cmd/supervise-daemon/*/supervise-daemon"))
	}
	if len(matches) == 0 {
		t.Skip("supervise-daemon binary not in runfiles")
	}
	abs, _ := filepath.Abs(matches[0])
	return abs
}

// sd runs supervise-daemon and returns its status and output.
func sd(t *testing.T, args ...string) (int, string) {
	cmd := exec.Command(binary(t), args...)
	out, err := cmd.CombinedOutput()
	if ee, ok := err.(*exec.ExitError); ok {
		return ee.ExitCode(), string(out)
	}
	if err != nil {
		t.Fatal(err)
	}
	return 0, string(out)
}

// waitFor polls cond for up to ten seconds.
func waitFor(t *testing.T, what string, cond func() bool) {
	deadline := time.Now().Add(10 * time.Second)
	for !cond() {
		if time.Now().After(deadline) {
			t.Fatalf("timed out waiting for %s", what)
		}
		time.Sleep(50 * time.Millisecond)
	}
}

func TestStartReadyRestartStop(t *testing.T) {
	dir := t.TempDir()
	pidfile, ready, log := filepath.Join(dir, "sup.pid"), filepath.Join(dir, "ready"), filepath.Join(dir, "svc.log")
	starts := filepath.Join(dir, "starts")
	script := "echo $$ > " + filepath.Join(dir, "child.pid") + "; echo start >> " + starts + "; touch " + ready + "; echo hello-from-service; exec sleep 60"
	code, out := sd(t, "svc", "--start", "--pidfile", pidfile, "--ready-file", ready, "--ready-timeout", "10s",
		"--respawn-delay", "100ms", "--respawn-policy", "always", "--stdout", log, "--", "/bin/sh", "-c", script)
	if code != 0 {
		t.Fatalf("start: %d %s", code, out)
	}
	if code, _ := sd(t, "svc", "--status", "--pidfile", pidfile); code != 0 {
		t.Fatalf("status after start: %d", code)
	}
	childPid := readPid(t, filepath.Join(dir, "child.pid"))
	_ = os.Remove(ready)
	if err := syscall.Kill(childPid, syscall.SIGKILL); err != nil {
		t.Fatal(err)
	}
	waitFor(t, "a restart", func() bool { return strings.Count(readFile(starts), "start") >= 2 })
	if code, out := sd(t, "svc", "--stop", "--pidfile", pidfile); code != 0 {
		t.Fatalf("stop: %d %s", code, out)
	}
	if code, _ := sd(t, "svc", "--status", "--pidfile", pidfile); code != 3 {
		t.Fatalf("status after stop: %d", code)
	}
	if !strings.Contains(readFile(log), "hello-from-service") {
		t.Fatalf("log: %q", readFile(log))
	}
}

func TestAServiceThatNeverBecomesReadyFailsTheStart(t *testing.T) {
	dir := t.TempDir()
	pidfile := filepath.Join(dir, "sup.pid")
	code, out := sd(t, "svc", "--start", "--pidfile", pidfile, "--ready-file", filepath.Join(dir, "never"),
		"--ready-timeout", "1s", "--respawn-policy", "no", "--stdout", filepath.Join(dir, "log"), "--", "/bin/sleep", "30")
	if code == 0 {
		t.Fatalf("start succeeded: %s", out)
	}
	_, _ = sd(t, "svc", "--stop", "--pidfile", pidfile)
}

func TestARelativeCommandAndABadNameAreRefused(t *testing.T) {
	dir := t.TempDir()
	if code, _ := sd(t, "svc", "--start", "--pidfile", filepath.Join(dir, "p"), "--", "sleep", "1"); code == 0 {
		t.Fatal("relative command accepted")
	}
	if code, _ := sd(t, "../evil", "--status"); code != 2 {
		t.Fatalf("bad name: %d", code)
	}
}

func readFile(p string) string {
	b, _ := os.ReadFile(p) // #nosec G304 -- a test fixture
	return string(b)
}

func readPid(t *testing.T, p string) int {
	var pid int
	waitFor(t, "the child's pid", func() bool {
		n, err := strconv.Atoi(strings.TrimSpace(readFile(p)))
		pid = n
		return err == nil
	})
	return pid
}

// minikern has no /proc/self/exe: the re-exec path must still be found.
func TestSelfPathWithoutProcSelfExe(t *testing.T) {
	noExe := func() (string, error) { return "", errors.New("readlink /proc/self/exe: invalid argument") }
	notFound := func(string) (string, error) { return "", errors.New("not found") }
	onPath := func(string) (string, error) { return "/usr/sbin/supervise-daemon", nil }
	cases := []struct {
		name, argv0, want string
		look              func(string) (string, error)
	}{
		{"absolute argv0", "/sbin/supervise-daemon", "/sbin/supervise-daemon", notFound},
		{"bare argv0 on PATH", "supervise-daemon", "/usr/sbin/supervise-daemon", onPath},
		{"nothing works", "supervise-daemon", installedPath, notFound},
	}
	for _, c := range cases {
		if got, err := selfPath(noExe, c.argv0, c.look); err != nil || got != c.want {
			t.Errorf("%s: got %q, %v; want %q", c.name, got, err, c.want)
		}
	}
	exe := func() (string, error) { return "/proc/says/this", nil }
	if got, _ := selfPath(exe, "/sbin/x", notFound); got != "/proc/says/this" {
		t.Errorf("a working os.Executable should win, got %q", got)
	}
}

func BenchmarkSelfPath(b *testing.B) {
	noExe := func() (string, error) { return "", errors.New("no") }
	for b.Loop() {
		_, _ = selfPath(noExe, "/sbin/supervise-daemon", nil)
	}
}
