// timesyncd sets the board's wall clock from a time server (SNTP, RFC 4330)
// at start and every hour. A QuokkaOS service.
package main

import (
	"context"
	"flag"
	"fmt"
	"log"
	"net"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"
)

var (
	servers   = flag.String("servers", "pool.ntp.org:123,time.cloudflare.com:123", "time servers to ask, in order (host:port, comma separated)")
	every     = flag.Duration("every", time.Hour, "how often to set the clock again once it is set")
	retry     = flag.Duration("retry", 10*time.Second, "how soon to ask again while no server has answered")
	timeout   = flag.Duration("timeout", 3*time.Second, "how long to wait for one server's answer")
	readyFile = flag.String("ready-file", "", "create this file once the clock is set, or once -boot-wait passes without an answer (for supervise-daemon's ready_file)")
	bootWait  = flag.Duration("boot-wait", 20*time.Second, "how long the boot may wait for the first answer before -ready-file is created anyway")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Sets the wall clock from a time server (SNTP) and keeps it set.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

// serverList is the -servers flag as a list: trimmed, empty entries
// dropped, each a host:port. Nothing left is an error.
func serverList(flagValue string) ([]string, error) {
	var out []string
	for _, s := range strings.Split(flagValue, ",") {
		if s = strings.TrimSpace(s); s != "" {
			if _, _, err := net.SplitHostPort(s); err != nil {
				return nil, fmt.Errorf("server %q: %w", s, err)
			}
			out = append(out, s)
		}
	}
	if len(out) == 0 {
		return nil, errNoServers
	}
	return out, nil
}

func main() {
	flag.Parse()
	list, err := serverList(*servers)
	if err != nil {
		fmt.Fprintln(os.Stderr, "timesyncd:", err)
		flag.Usage()
		os.Exit(1)
	}
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	newSystemSyncer(list, *timeout, *readyFile).run(ctx, *retry, *every, *bootWait)
}

// newSystemSyncer is the service over the real network and the system clock.
func newSystemSyncer(list []string, timeout time.Duration, readyFile string) *syncer {
	return &syncer{net: udpExchanger{timeout: timeout}, clock: systemClock{}, servers: list,
		log: log.New(os.Stderr, "", log.LstdFlags), ready: fileMarker{path: readyFile}, woke: kernelRestores{}}
}
