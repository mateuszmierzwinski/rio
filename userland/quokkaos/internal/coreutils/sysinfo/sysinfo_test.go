package sysinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

// passwdFixture and groupFixture are the users and groups the tests know.
const (
	passwdFixture = "root:x:0:0:root:/root:/bin/sh\nquokka:x:1000:1000::/home/quokka:/bin/sh\n" +
		"daemon:x:2:2::/:/sbin/nologin\n"
	groupFixture = "root:x:0:\nquokka:x:1000:\nwheel:x:10:quokka,root\nvideo:x:44:quokka\n"
)

// usersBench is a bench whose /etc lists passwdFixture and groupFixture.
func usersBench() *coretest.Bench {
	b := coretest.NewBench()
	b.FS.WriteFile("/etc/passwd", passwdFixture, 0o644)
	b.FS.WriteFile("/etc/group", groupFixture, 0o644)
	return b
}

// expect checks one run's output, error output and status exactly; wantErr
// "*" accepts any error output.
func expect(t *testing.T, got coretest.Result, wantOut, wantErr string, wantStatus int) {
	t.Helper()
	if got.Out != wantOut || (wantErr != "*" && got.Err != wantErr) || got.Status != wantStatus {
		t.Errorf("got out %q err %q status %d; want out %q err %q status %d",
			got.Out, got.Err, got.Status, wantOut, wantErr, wantStatus)
	}
}

func TestToolsHasEveryCommand(t *testing.T) {
	names := []string{"echo", "printf", "true", "false", "env", "printenv", "sleep", "date", "uname", "hostname",
		"arch", "id", "whoami", "groups", "logname", "nproc", "tty", "kill", "nohup", "expr", "factor"}
	tools := Tools()
	if len(tools) != len(names) {
		t.Errorf("%d tools, want %d", len(tools), len(names))
	}
	for _, n := range names {
		if tools[n] == nil {
			t.Errorf("no %s", n)
		}
	}
}

func TestTrueAndFalse(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(trueTool{}, "", "--bogus", "x"), "", "", 0)
	expect(t, b.Run(falseTool{}, "", "--help"), "", "", 1)
}
