package sysinfo

import (
	"reflect"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// programBench is a bench with an executable /bin/ls and a non-executable
// /bin/notes.
func programBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/bin/ls", "#!", 0o755)
	b.FS.WriteFile("/bin/notes", "text", 0o644)
	b.Environ = []string{"PATH=/bin", "HOME=/root", "LANG=C"}
	return b
}

func TestEnvPrints(t *testing.T) {
	b := programBench()
	expect(t, b.Run(envTool{}, ""), "PATH=/bin\nHOME=/root\nLANG=C\n", "", 0)
	expect(t, b.Run(envTool{}, "", "-0"), "PATH=/bin\x00HOME=/root\x00LANG=C\x00", "", 0)
	expect(t, b.Run(envTool{}, "", "-i", "A=1", "B=2"), "A=1\nB=2\n", "", 0)
	expect(t, b.Run(envTool{}, "", "-u", "HOME", "-uLANG"), "PATH=/bin\n", "", 0)
	expect(t, b.Run(envTool{}, "", "--unset=PATH", "HOME=/x"), "LANG=C\nHOME=/x\n", "", 0)
	expect(t, b.Run(envTool{}, "", "-", "X=1"), "X=1\n", "", 0)
}

func TestEnvRunsTheCommand(t *testing.T) {
	b := programBench()
	expect(t, b.Run(envTool{}, "", "-i", "PATH=/bin", "A=1", "ls", "-l", "-u"), "", "", 0)
	want := [][]string{{"/bin/ls", "ls", "-l", "-u"}}
	if !reflect.DeepEqual(b.Sys.Execed, want) {
		t.Errorf("exec'd %q", b.Sys.Execed)
	}
	expect(t, b.Run(envTool{}, "", "--", "/bin/ls"), "", "", 0)
	if got := b.Sys.Execed[1][0]; got != "/bin/ls" {
		t.Errorf("a path is run as given: %q", got)
	}
}

func TestEnvFailures(t *testing.T) {
	b := programBench()
	expect(t, b.Run(envTool{}, "", "nosuch"), "", "env: 'nosuch': No such file or directory\n", 127)
	expect(t, b.Run(envTool{}, "", "notes"), "", "env: 'notes': Permission denied\n", 126)
	expect(t, b.Run(envTool{}, "", "-i", "ls"), "", "", 0) // no PATH: execvp's default
	expect(t, b.Run(envTool{}, "", "-x"), "", "env: invalid option -- 'x'\nTry 'env --help' for more information.\n", 125)
	expect(t, b.Run(envTool{}, "", "-u"), "", "*", 125)
	expect(t, b.Run(envTool{}, "", "--bogus"), "", "*", 125)
	expect(t, b.Run(envTool{}, "", "-0", "ls"), "", "*", 125)
	expect(t, b.Run(envTool{}, "", "-u", "A=B"), "", "*", 125)
}

func TestPrintenv(t *testing.T) {
	b := programBench()
	expect(t, b.Run(printenvTool{}, ""), "PATH=/bin\nHOME=/root\nLANG=C\n", "", 0)
	expect(t, b.Run(printenvTool{}, "", "HOME", "LANG"), "/root\nC\n", "", 0)
	expect(t, b.Run(printenvTool{}, "", "-0", "HOME"), "/root\x00", "", 0)
	expect(t, b.Run(printenvTool{}, "", "HOME", "NOPE"), "/root\n", "", 1)
	expect(t, b.Run(printenvTool{}, "", "HOME=/root"), "", "", 1)
	expect(t, b.Run(printenvTool{}, "", "-q"), "", "*", 2)
}

func TestNohup(t *testing.T) {
	b := programBench()
	expect(t, b.Run(nohupTool{}, "", "ls", "-a"), "", "", 0)
	if !b.Sys.Hangup || !reflect.DeepEqual(b.Sys.Execed, [][]string{{"/bin/ls", "ls", "-a"}}) {
		t.Errorf("hangup %v, exec'd %q", b.Sys.Hangup, b.Sys.Execed)
	}
	if b.Sys.Redirected != "" {
		t.Errorf("no terminal, yet the output went to %q", b.Sys.Redirected)
	}
	b.Sys.TTY = "/dev/ttyS0"
	expect(t, b.Run(nohupTool{}, "", "--", "ls"), "", "nohup: ignoring input and appending output to 'nohup.out'\n", 0)
	if _, err := b.FS.Stat("/nohup.out"); b.Sys.Redirected != "nohup.out" || err != nil {
		t.Errorf("redirected to %q, nohup.out: %v", b.Sys.Redirected, err)
	}
	b.Sys.TTY = ""
	expect(t, b.Run(nohupTool{}, ""), "", "*", 125)
	expect(t, b.Run(nohupTool{}, "", "nosuch"), "", "nohup: 'nosuch': No such file or directory\n", 127)
	expect(t, b.Run(nohupTool{}, "", "notes"), "", "*", 126)
}

// TestNohupFallsBackToHome: a working directory nohup.out cannot be
// created in sends the output to $HOME/nohup.out, created mode 0600.
func TestNohupFallsBackToHome(t *testing.T) {
	b := programBench()
	b.Sys.TTY = "/dev/ttyS0"
	b.FS.MkdirAll("/root")
	b.FS.Cwd = "/gone"
	expect(t, b.Run(nohupTool{}, "", "ls"), "", "nohup: ignoring input and appending output to '/root/nohup.out'\n", 0)
	if b.Sys.Redirected != "/root/nohup.out" {
		t.Errorf("redirected to %q", b.Sys.Redirected)
	}
	if fi, err := b.FS.Stat("/root/nohup.out"); err != nil || fi.Mode().Perm() != 0o600 {
		t.Errorf("nohup.out: %v %v", fi, err)
	}
}

// TestNohupWithNowhereToWrite: when neither file opens, both failures are
// reported, status is 125 and nothing is run, as GNU's.
func TestNohupWithNowhereToWrite(t *testing.T) {
	b := programBench()
	b.Sys.TTY = "/dev/ttyS0"
	b.FS.Cwd = "/gone"
	expect(t, b.Run(nohupTool{}, "", "ls"), "", "nohup: failed to open 'nohup.out': No such file or directory\n"+
		"nohup: failed to open '/root/nohup.out': No such file or directory\n", statusNohupFailure)
	if len(b.Sys.Execed) != 0 || b.Sys.Redirected != "" {
		t.Errorf("ran %q, redirected to %q", b.Sys.Execed, b.Sys.Redirected)
	}
}

// TestNohupRedirectionFailing: the file opens but cannot be made the
// output: reported, 125, nothing run.
func TestNohupRedirectionFailing(t *testing.T) {
	b := programBench()
	b.Sys.TTY = "/dev/ttyS0"
	b.Sys.RedirectErrs = map[string]error{"nohup.out": syscall.EBADF}
	expect(t, b.Run(nohupTool{}, "", "ls"), "", "nohup: ignoring input and appending output to 'nohup.out'\n"+
		"nohup: failed to open 'nohup.out': Bad file descriptor\n", statusNohupFailure)
	if len(b.Sys.Execed) != 0 {
		t.Errorf("ran %q", b.Sys.Execed)
	}
}
