package sysinfo

import (
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

func TestIDDefaultLine(t *testing.T) {
	b := usersBench()
	expect(t, b.Run(idTool{}, ""), "uid=0(root) gid=0(root) groups=0(root)\n", "", 0)
	b.Sys.Who = coreutils.IDs{UID: 1000, GID: 1000, EUID: 0, EGID: 1000, Groups: []int{10, 44, 555}}
	expect(t, b.Run(idTool{}, ""),
		"uid=1000(quokka) gid=1000(quokka) euid=0(root) groups=1000(quokka),10(wheel),44(video),555\n", "", 0)
	expect(t, b.Run(idTool{}, "", "quokka"), "uid=1000(quokka) gid=1000(quokka) groups=1000(quokka),10(wheel),44(video)\n", "", 0)
	expect(t, b.Run(idTool{}, "", "0"), "uid=0(root) gid=0(root) groups=0(root),10(wheel)\n", "", 0)
}

func TestIDOnly(t *testing.T) {
	b := usersBench()
	b.Sys.Who = coreutils.IDs{UID: 1000, GID: 1000, EUID: 0, EGID: 1000, Groups: []int{10}}
	cases := []struct {
		args []string
		want string
	}{
		{[]string{"-u"}, "0\n"}, {[]string{"-ur"}, "1000\n"}, {[]string{"-un"}, "root\n"}, {[]string{"-unr"}, "quokka\n"},
		{[]string{"-g"}, "1000\n"}, {[]string{"-g", "-n"}, "quokka\n"}, {[]string{"-G"}, "1000 10\n"},
		{[]string{"-Gn"}, "quokka wheel\n"}, {[]string{"-Gnz"}, "quokka\x00wheel\x00"},
	}
	for _, c := range cases {
		r := b.Run(idTool{}, "", c.args...)
		if r.Out != c.want || r.Status != 0 {
			t.Errorf("id %q = %q (%q), want %q", c.args, r.Out, r.Err, c.want)
		}
	}
	expect(t, b.Run(idTool{}, "", "-u", "quokka"), "1000\n", "", 0)
}

func TestIDErrors(t *testing.T) {
	b := usersBench()
	expect(t, b.Run(idTool{}, "", "-ug"), "", "id: cannot print \"only\" of more than one choice\nTry 'id --help' for more information.\n", 1)
	expect(t, b.Run(idTool{}, "", "-n"), "", "*", 1)
	expect(t, b.Run(idTool{}, "", "-z"), "", "*", 1)
	expect(t, b.Run(idTool{}, "", "nobody"), "", "id: 'nobody': no such user\n", 1)
	expect(t, b.Run(idTool{}, "", "-x"), "", "*", 2)
	b.Sys.Who = coreutils.IDs{UID: 4242, EUID: 4242}
	expect(t, b.Run(idTool{}, "", "-un"), "4242\n", "id: cannot find name for user ID 4242\n", 1)
}

func TestWhoamiAndLogname(t *testing.T) {
	b := usersBench()
	b.Sys.Who = coreutils.IDs{UID: 0, EUID: 1000}
	expect(t, b.Run(whoamiTool{}, ""), "quokka\n", "", 0)
	expect(t, b.Run(lognameTool{}, ""), "quokka\n", "", 0)
	expect(t, b.Run(whoamiTool{}, "", "x"), "", "*", 1)
	expect(t, b.Run(lognameTool{}, "", "-x"), "", "*", 2)
	b.Sys.Who = coreutils.IDs{EUID: 77}
	expect(t, b.Run(whoamiTool{}, ""), "", "whoami: cannot find name for user ID 77\n", 1)
}

func TestGroups(t *testing.T) {
	b := usersBench()
	b.Sys.Who = coreutils.IDs{UID: 1000, GID: 1000, EUID: 1000, EGID: 1000, Groups: []int{10, 44}}
	expect(t, b.Run(groupsTool{}, ""), "quokka wheel video\n", "", 0)
	expect(t, b.Run(groupsTool{}, "", "root", "quokka"), "root : root wheel\nquokka : quokka wheel video\n", "", 0)
	expect(t, b.Run(groupsTool{}, "", "nobody", "daemon"), "daemon : 2\n", "*", 1)
	expect(t, b.Run(groupsTool{}, "", "-x"), "", "*", 2)
}
