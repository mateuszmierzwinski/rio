package shell

import (
	"errors"
	"io"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/stats"
)

// The kernel's files uptime reads.
const (
	procUptime  = "/proc/uptime"
	procLoadavg = "/proc/loadavg"
)

// errNoLoad is a /proc/loadavg that does not hold a load line.
var errNoLoad = errors.New("/proc/loadavg: not a load average line")

// uptimeCmd prints how long the machine has been up and its load averages.
type uptimeCmd struct{}

func (uptimeCmd) Help() string {
	return "uptime [-s]         time, time since boot, load averages (-s: when it booted)"
}

func (uptimeCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	up, err := s.readFirstLine(procUptime)
	if err != nil {
		return s.fail(errOut, "uptime", err)
	}
	seconds, now := stats.ParseUptime(up), time.Now()
	if len(args) > 1 && args[1] == "-s" {
		boot := now.Add(-time.Duration(seconds * float64(time.Second)))
		_, _ = io.WriteString(out, boot.Format("2006-01-02 15:04:05")+"\n")
		return 0
	}
	line, err := s.readFirstLine(procLoadavg)
	load, ok := stats.ParseLoad(line)
	if err != nil || !ok {
		return s.fail(errOut, "uptime", firstErr(err, errNoLoad))
	}
	_, _ = io.WriteString(out, stats.UptimeLine(now, seconds, load)+"\n")
	return 0
}

// readFirstLine is the first line of a file, read through the shell's
// file system port.
func (s *Shell) readFirstLine(path string) (string, error) {
	data, err := s.fs.ReadFile(path)
	if err != nil {
		return "", err
	}
	line, _, _ := strings.Cut(string(data), "\n")
	return line, nil
}
