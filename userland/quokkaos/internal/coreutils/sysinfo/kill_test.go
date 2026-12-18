package sysinfo

import (
	"reflect"
	"strings"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils/coretest"
)

func TestKillSends(t *testing.T) {
	b := coretest.NewBench()
	for _, args := range [][]string{{"42"}, {"-9", "42"}, {"-s", "HUP", "42"}, {"-SIGUSR1", "42", "43"},
		{"-n", "2", "42"}, {"--signal=int", "42"}, {"-sRTMIN+1", "42"}} {
		if r := b.Run(killTool{}, "", args...); r.Status != 0 {
			t.Errorf("kill %q: %+v", args, r)
		}
	}
	want := []string{"42 terminated", "42 killed", "42 hangup", "42 user defined signal 1",
		"43 user defined signal 1", "42 interrupt", "42 interrupt", "42 signal 35"}
	if !reflect.DeepEqual(b.Sys.Killed, want) {
		t.Errorf("killed %q", b.Sys.Killed)
	}
}

func TestKillList(t *testing.T) {
	b := coretest.NewBench()
	r := b.Run(killTool{}, "", "-l")
	lines := strings.Split(strings.TrimSuffix(r.Out, "\n"), "\n")
	if r.Status != 0 || len(lines) != 62 || lines[0] != "HUP" || lines[30] != "SYS" || lines[31] != "RTMIN" ||
		lines[46] != "RTMIN+15" || lines[47] != "RTMAX-14" || lines[61] != "RTMAX" {
		t.Errorf("kill -l: %d lines %q", len(lines), r.Out)
	}
	expect(t, b.Run(killTool{}, "", "-l", "9", "137", "KILL", "sigterm"), "KILL\nKILL\n9\n15\n", "", 0)
	expect(t, b.Run(killTool{}, "", "-L", "9"), " 9 KILL     Killed\n", "", 0)
	r = b.Run(killTool{}, "", "-t")
	if !strings.HasPrefix(r.Out, " 1 HUP      Hangup\n 2 INT      Interrupt\n") || !strings.Contains(r.Out, "\n64 RTMAX    Real-time signal 30\n") {
		t.Errorf("kill -t: %q", r.Out)
	}
}

func TestKillErrors(t *testing.T) {
	b := coretest.NewBench()
	expect(t, b.Run(killTool{}, ""), "", "kill: no process ID specified\nTry 'kill --help' for more information.\n", 1)
	expect(t, b.Run(killTool{}, "", "-s", "BOGUS", "1"), "", "kill: 'BOGUS': invalid signal\nTry 'kill --help' for more information.\n", 1)
	expect(t, b.Run(killTool{}, "", "-s"), "", "*", 1)
	expect(t, b.Run(killTool{}, "", "-9", "-15", "1"), "", "kill: multiple signals specified\nTry 'kill --help' for more information.\n", 1)
	expect(t, b.Run(killTool{}, "", "abc"), "", "kill: 'abc': invalid process id\n", 1)
	expect(t, b.Run(killTool{}, "", "-l", "99"), "", "kill: '99': invalid signal\n", 1)
	expect(t, b.Run(killTool{}, "", "--bogus"), "", "*", 1)
	b.Sys.Err = errPermissionFixture
	expect(t, b.Run(killTool{}, "", "1"), "", "kill: 1: Operation not permitted\n", 1)
}
