package sysinfo

import (
	"errors"
	"syscall"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// errPermissionFixture is what the fake machine refuses a change with.
var errPermissionFixture = error(syscall.EPERM)

func TestUname(t *testing.T) {
	b := coretest.NewBench()
	cases := map[string][]string{
		"minikern\n": nil,
		"minikern quokka 1.0 QuokkaOS riscv64 QuokkaOS\n": {"-a"},
		"quokka riscv64\n":        {"-mn"},
		"unknown unknown\n":       {"-p", "-i"},
		"QuokkaOS\n":              {"--operating-system"},
		"minikern 1.0 QuokkaOS\n": {"-srv"},
	}
	for want, args := range cases {
		r := b.Run(unameTool{}, "", args...)
		if r.Out != want || r.Status != 0 {
			t.Errorf("uname %q = %q, want %q", args, r.Out, want)
		}
	}
	expect(t, b.Run(unameTool{}, "", "x"), "", "uname: extra operand 'x'\nTry 'uname --help' for more information.\n", 1)
	expect(t, b.Run(unameTool{}, "", "-q"), "", "*", 2)
}

func TestArch(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(archTool{}, ""), "riscv64\n", "", 0)
	expect(t, b.Run(archTool{}, "", "x"), "", "*", 1)
	expect(t, b.Run(archTool{}, "", "-m"), "", "*", 2)
}

func TestHostname(t *testing.T) {
	b := coretest.NewBench()
	b.Sys.Name.Nodename = "quokka.lan.example"
	expect(t, b.Run(hostnameTool{}, ""), "quokka.lan.example\n", "", 0)
	expect(t, b.Run(hostnameTool{}, "", "-s"), "quokka\n", "", 0)
	expect(t, b.Run(hostnameTool{}, "", "-d"), "lan.example\n", "", 0)
	expect(t, b.Run(hostnameTool{}, "", "-f"), "quokka.lan.example\n", "", 0)
	expect(t, b.Run(hostnameTool{}, "", "wombat"), "", "", 0)
	if b.Sys.SetName != "wombat" {
		t.Errorf("set %q", b.Sys.SetName)
	}
	b.FS.WriteFile("/etc/hostname", "# the name\n\n  numbat  \nother\n", 0o644)
	expect(t, b.Run(hostnameTool{}, "", "-F", "/etc/hostname"), "", "", 0)
	if b.Sys.SetName != "numbat" {
		t.Errorf("-F set %q", b.Sys.SetName)
	}
}

func TestHostnameErrors(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(hostnameTool{}, "", "-F", "/nope"), "", "hostname: /nope: No such file or directory\n", 1)
	b.FS.WriteFile("/empty", "# only a comment\n", 0o644)
	expect(t, b.Run(hostnameTool{}, "", "-F", "/empty"), "", "hostname: /empty: no host name in file\n", 1)
	expect(t, b.Run(hostnameTool{}, "", "a", "b"), "", "*", 1)
	expect(t, b.Run(hostnameTool{}, "", "-x"), "", "*", 2)
	b.Sys.Err = errPermissionFixture
	expect(t, b.Run(hostnameTool{}, "", "x"), "", "hostname: you must be root to change the host name\n", 1)
	b.Sys.Err = errors.New("busy")
	expect(t, b.Run(hostnameTool{}, "", "x"), "", "hostname: busy\n", 1)
}

func TestNproc(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(nprocTool{}, ""), "4\n", "", 0)
	expect(t, b.Run(nprocTool{}, "", "--ignore=1"), "3\n", "", 0)
	expect(t, b.Run(nprocTool{}, "", "--ignore=9"), "1\n", "", 0)
	b.Environ = append(b.Environ, "OMP_NUM_THREADS=8,2", "OMP_THREAD_LIMIT=6")
	expect(t, b.Run(nprocTool{}, ""), "6\n", "", 0)
	expect(t, b.Run(nprocTool{}, "", "--all"), "4\n", "", 0)
	expect(t, b.Run(nprocTool{}, "", "--ignore=x"), "", "*", 1)
	expect(t, b.Run(nprocTool{}, "", "x"), "", "*", 1)
	expect(t, b.Run(nprocTool{}, "", "-z"), "", "*", 2)
}

func TestTTY(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(ttyTool{}, ""), "not a tty\n", "", 1)
	expect(t, b.Run(ttyTool{}, "", "-s"), "", "", 1)
	b.Sys.TTY = "/dev/ttyS0"
	expect(t, b.Run(ttyTool{}, ""), "/dev/ttyS0\n", "", 0)
	expect(t, b.Run(ttyTool{}, "", "--silent"), "", "", 0)
	expect(t, b.Run(ttyTool{}, "", "x"), "", "*", 2)
	expect(t, b.Run(ttyTool{}, "", "-x"), "", "*", 2)
}
