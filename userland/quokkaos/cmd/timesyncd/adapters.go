package main

import (
	"context"
	"net"
	"os"
	"strconv"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/coreos"
)

// udpExchanger is SNTP over UDP with a deadline.
type udpExchanger struct{ timeout time.Duration }

func (u udpExchanger) Exchange(ctx context.Context, server string, request func(time.Time) []byte) ([]byte, time.Time, time.Time, error) {
	var d net.Dialer
	conn, err := d.DialContext(ctx, "udp", server)
	if err != nil {
		return nil, time.Time{}, time.Time{}, err
	}
	defer func() { _ = conn.Close() }()
	_ = conn.SetDeadline(time.Now().Add(u.timeout))
	sent := time.Now()
	if _, err = conn.Write(request(sent)); err != nil {
		return nil, sent, time.Time{}, err
	}
	buf := make([]byte, 512)
	n, err := conn.Read(buf)
	return buf[:n], sent, time.Now(), err
}

// systemClock is the kernel's CLOCK_REALTIME.
type systemClock struct{}

func (systemClock) Now() time.Time { return time.Now() }

// Set calls clock_settime(CLOCK_REALTIME), the same call `date -s` makes.
func (systemClock) Set(t time.Time) error { return coreos.SetRealtime(t) }

// fileMarker marks readiness by creating a file, which supervise-daemon's
// ready_file check waits for. An empty path marks nothing: timesyncd run by
// hand has no supervisor waiting on it.
type fileMarker struct{ path string }

// MarkReady creates the file (empty, 0644; an old one is replaced).
func (m fileMarker) MarkReady() error {
	if m.path == "" {
		return nil
	}
	return os.WriteFile(m.path, nil, 0o644) // #nosec G306 -- a readiness flag with no content; anyone may see that the clock is set
}

// hibernatePath is the kernel's account of its hibernations.
const hibernatePath = "/proc/hibernate"

// kernelRestores reads the count of restores from the kernel.
type kernelRestores struct{}

// Count gives the number after "restores:", 0 when the file or the line is not there.
func (kernelRestores) Count() uint64 {
	text, err := os.ReadFile(hibernatePath)
	if err != nil {
		return 0
	}
	return restoresIn(string(text))
}

// restoresIn finds the count in the kernel's text.
func restoresIn(text string) uint64 {
	for _, line := range strings.Split(text, "\n") {
		if value, found := strings.CutPrefix(line, "restores: "); found {
			n, _ := strconv.ParseUint(strings.TrimSpace(value), 10, 64)
			return n
		}
	}
	return 0
}
