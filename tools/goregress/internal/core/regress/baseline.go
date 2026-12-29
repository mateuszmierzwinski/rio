package regress

// DefaultBaseline is what worked on the board on 2026-12-18 and must keep
// working: docs/gpu/go-regression.md, confirmed by Matt (plan B6.1). A change
// to what the board runs changes this table and that file together.
func DefaultBaseline() Baseline {
	return Baseline{
		Services: []string{"hostname", "timesyncd", "qmcd", "sshd", "statsd"},
		HTTP: []HTTPExpectation{
			{Name: "statsd answers", Port: 8088, Path: "/", WantCode: 200},
			{Name: "qmcd health", Port: 9910, Path: "/v1/health", WantCode: 200, WantBody: `"ok":true`},
		},
		Commands: append(daemonHelp(), userCommands()...),
	}
}

// daemonHelp is every Go program whose `-h` exits 0 (measured on the board,
// 2026-12-18). `-h` is safe for each: flag.Parse runs before anything else,
// checked in its main for init and reboot.
func daemonHelp() []CommandExpectation {
	programs := []string{
		"/sbin/init", "/sbin/openrc", "/sbin/openrc-run", "/bin/rc", "/sbin/rc-service",
		"/sbin/rc-status", "/sbin/rc-update", "/sbin/start-stop-daemon", "/sbin/reboot",
		"/bin/sshd", "/bin/statsd", "/bin/qmcd", "/sbin/timesyncd", "/bin/binnacle",
		"/bin/top", "/bin/less", "/bin/nanog", "/sbin/xfscheck", "/bin/coreutils", "/bin/sh",
	}
	out := make([]CommandExpectation, 0, len(programs))
	for _, p := range programs {
		out = append(out, CommandExpectation{Name: p + " -h", Command: p + " -h </dev/null >/dev/null 2>&1"})
	}
	return out
}

// userCommands exercise what a user does on the board, through the programs
// whose `-h` is not their health path (the nettools and coreutils multicall
// binaries, supervise-daemon's flag set exits 2) and through the shell.
func userCommands() []CommandExpectation {
	return []CommandExpectation{
		{Name: "shell", Command: "echo shell-ok", WantStdout: "shell-ok"},
		{Name: "uname", Command: "uname -s", WantStdout: "minikern"},
		{Name: "proc version", Command: "cat /proc/version", WantStdout: "minikern version"},
		{Name: "ls and wc", Command: "ls /bin | wc -l", WantStdout: ""},
		{Name: "sort and uniq", Command: "printf 'b\\na\\nb\\n' | sort | uniq -c", WantStdout: "2 b"},
		{Name: "sed and grep", Command: "echo abc | sed s/b/X/ | grep aXc", WantStdout: "aXc"},
		{Name: "sha256sum", Command: "printf abc | sha256sum", WantStdout: "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
		{Name: "base64", Command: "printf rio | base64", WantStdout: "cmlv"},
		{Name: "files in /tmp", Command: "d=$(mktemp -d) && echo x > $d/f && cp $d/f $d/g && cat $d/g && rm -r $d", WantStdout: "x"},
		{Name: "date", Command: "date +%Y", WantStdout: "20"},
		{Name: "ping loopback", Command: "ping -c 1 127.0.0.1", WantStdout: "1 packets transmitted, 1 received"},
		{Name: "ifconfig", Command: "ifconfig", WantStdout: "lo"},
		{Name: "netstat", Command: "netstat", WantStdout: "Active Internet connections"},
		{Name: "rc-status", Command: "rc-status", WantStdout: "Runlevel: default"},
		{Name: "less as a filter", Command: "echo paged | less", WantStdout: "paged"},
		{Name: "a native window opens", Command: nativeWindow, WantStdout: "System Settings"},
	}
}

// nativeWindow starts a program of RIO's own toolkit and looks for its window
// in the display server's list. Added on 2026-12-28 with Matt's OK, after a
// kernel fault (every wait on a futex shared between programs returned at
// once) left no native program with a window and passed this suite, which
// opened none. It waits for the desktop first: the suite runs right after a
// boot.
const nativeWindow = "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do test -e /run/displayd.status && break; sleep 2; done; " +
	"/usr/bin/rio-settings >/dev/null 2>&1 & p=$!; sleep 5; grep 'System Settings' /run/displayd.windows; kill $p"
