package nettools

import (
	"context"
	"errors"
	"fmt"
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// Ping's limits, iputils' for an ordinary user: a request every 200 ms at
// most (no flooding the network), and data that fits one frame.
const (
	minInterval  = 200 * time.Millisecond
	maxPingData  = 1472 // 1500 - 20 (IP) - 8 (ICMP)
	pollSlice    = 100 * time.Millisecond
	ipICMPHeader = 28
	pingUsage    = "ping [-4|-6] [-c count] [-i interval] [-W timeout] [-s size] [-q] host"
)

// pingTool sends ICMP echo requests through a ping socket, as iputils'
// ping does, until -c runs out or ^C, then prints the statistics.
type pingTool struct {
	pinger Pinger
	clock  Clock
}

func (t pingTool) Run(ctx context.Context, args []string, out, errOut io.Writer) int {
	o, err := parsePingArgs(args, errOut)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if o.dst, err = t.pinger.Resolve(ctx, o.host, o.family); err != nil {
		_, _ = fmt.Fprintf(errOut, "ping: %s: %v\n", o.host, err)
		return 2
	}
	conn, err := t.pinger.Open(familyOf(o.dst))
	if err != nil {
		return report(errOut, "ping: socket", err)
	}
	defer func() { _ = conn.Close() }()
	writePingHeader(out, o)
	r := &pingRun{clock: t.clock, conn: conn, o: o, out: out, errOut: errOut}
	r.run(ctx)
	writePingSummary(out, o, r.st, t.clock.Now().Sub(r.st.started))
	if r.st.received == 0 {
		return 1
	}
	return 0
}

// parsePingArgs reads -c -i -W -s -q -4 -6 and the host, refusing what iputils
// refuses an ordinary user.
func parsePingArgs(args []string, errOut io.Writer) (pingOptions, error) {
	fs := getopt.NewFlagSet("ping", pingUsage, errOut)
	count := fs.Int("c", 0, "stop after this many requests (0: until ^C)")
	interval := fs.Float64("i", 1, "seconds between requests (at least 0.2)")
	timeout := fs.Float64("W", 1, "seconds to wait for each reply")
	size := fs.Int("s", 56, "data bytes in each request (0 to 1472)")
	quiet := fs.Bool("q", false, "print only the statistics")
	only4 := fs.Bool("4", false, "IPv4 only")
	only6 := fs.Bool("6", false, "IPv6 only (the link: fe80::/10)")
	operands, err := getopt.Parse(fs, args, "q46", "ciWs")
	if err != nil {
		return pingOptions{}, err
	}
	o := pingOptions{count: *count, interval: seconds(*interval), timeout: seconds(*timeout), size: *size,
		quiet: *quiet, family: chosenFamily(*only4, *only6)}
	if len(operands) == 1 {
		o.host = operands[0]
	}
	if msg := checkPingOptions(o, len(operands)); msg != "" {
		_, _ = fmt.Fprintln(errOut, "ping: "+msg)
		return pingOptions{}, getopt.ErrUsage
	}
	return o, nil
}

// checkPingOptions is what is wrong with o, "" when nothing is.
func checkPingOptions(o pingOptions, operands int) string {
	switch {
	case o.family == bothFamilies:
		return "only one -4 or -6 option may be specified"
	case operands != 1:
		return "usage: " + pingUsage
	case o.count < 0:
		return "invalid -c value: must be 1 or more"
	case o.interval < minInterval:
		return "cannot flood; minimal interval allowed is 200ms"
	case o.timeout <= 0:
		return "invalid -W value: must be more than 0"
	case o.size < 0 || o.size > maxPingData:
		return fmt.Sprintf("invalid -s value: must be 0 to %d", maxPingData)
	}
	return ""
}

// pingRun is one run of ping: its socket, its options and what it counted.
type pingRun struct {
	clock       Clock
	conn        EchoConn
	o           pingOptions
	st          pingStats
	out, errOut io.Writer
}

// run sends the requests, one each interval, and collects the replies.
func (r *pingRun) run(ctx context.Context) {
	r.st.started = r.clock.Now()
	for seq := 1; (r.o.count == 0 || seq <= r.o.count) && ctx.Err() == nil; seq++ {
		sent := r.clock.Now()
		r.exchange(ctx, uint16(seq)) // #nosec G115 -- wraps as ICMP's sequence does
		if r.o.count != 0 && seq == r.o.count {
			break
		}
		r.clock.Sleep(ctx, r.o.interval-r.clock.Now().Sub(sent))
	}
}

// exchange sends one request and waits for its reply.
func (r *pingRun) exchange(ctx context.Context, seq uint16) {
	kind := echoKindOf(r.o.dst)
	msg := echoRequest(seq, r.o.size, kind)
	sent := r.clock.Now()
	r.st.sent++
	if err := r.conn.Send(r.o.dst, msg); err != nil {
		_, _ = fmt.Fprintf(r.errOut, "ping: sendmsg: %v\n", err)
		return
	}
	reply, ok := r.awaitReply(ctx, expectedReply{seq: seq, from: r.o.dst, kind: kind, deadline: sent.Add(r.o.timeout)})
	if !ok {
		return
	}
	rtt := r.clock.Now().Sub(sent)
	r.st.received++
	r.st.rtts = append(r.st.rtts, rtt)
	intact := sameData(msg, reply.Msg)
	if !intact {
		r.st.corrupted++
	}
	if !r.o.quiet {
		writePingReply(r.out, r.o, pingReply{seq: seq, bytes: len(reply.Msg), ttl: reply.TTL, rtt: rtt, intact: intact})
	}
}

// awaitReply waits until want.deadline for the reply to want.seq from the
// host pinged; a late reply to an earlier request is passed over. It looks
// at ctx between short waits, so ^C ends the wait at once.
func (r *pingRun) awaitReply(ctx context.Context, want expectedReply) (EchoReply, bool) {
	for ctx.Err() == nil {
		left := want.deadline.Sub(r.clock.Now())
		if left <= 0 {
			return EchoReply{}, false
		}
		reply, err := r.conn.Receive(min(left, pollSlice))
		if errors.Is(err, ErrNoReply) {
			continue
		}
		if err != nil {
			return EchoReply{}, false
		}
		if isExpected(want, reply) {
			return reply, true
		}
	}
	return EchoReply{}, false
}

// seconds is a number of seconds as a duration.
func seconds(s float64) time.Duration {
	return time.Duration(s * float64(time.Second))
}
