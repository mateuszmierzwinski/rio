package main

import (
	"context"
	"log"
	"net"
	"net/netip"
	"time"
)

const (
	namesAtOnce  = 32 // queries answered at the same time
	upstreamWait = 3 * time.Second
)

// names is the name service guests are given (the kernel hands them this
// computer as their resolver): a guest not yet through gets the welcome
// page's address for every name; one who is through gets the network's own
// answers. Nobody who is not a guest is answered at all.
type names struct {
	gate     gate
	upstream resolver
	logger   *log.Logger
	slots    chan struct{} // room for namesAtOnce queries in hand: a full room drops the next query
}

func newNames(g gate, upstream resolver, logger *log.Logger) *names {
	return &names{gate: g, upstream: upstream, logger: logger, slots: make(chan struct{}, namesAtOnce)}
}

// answerFor gives the answer to one query from one computer; nil for no answer.
func (n *names) answerFor(query []byte, from netip.Addr) []byte {
	state := n.gate.State()
	if !state.isGuest(from) {
		return nil
	}
	if state.isAdmitted(from) {
		answer, err := n.upstream.Resolve(query)
		if err != nil {
			return nil
		}
		return answer
	}
	answer, err := welcomeAnswer(query, state.address)
	if err != nil {
		return nil
	}
	return answer
}

// serve answers queries on the socket until the context ends. Each query is
// answered in a goroutine of its own, which ends with its answer or after
// upstreamWait; at most namesAtOnce run, and a query beyond that is dropped.
func (n *names) serve(ctx context.Context, socket net.PacketConn) {
	go func() {
		<-ctx.Done()
		_ = socket.Close() // ends the read below
	}()
	buffer := make([]byte, dnsPacketMost+1)
	for ctx.Err() == nil {
		size, from, err := socket.ReadFrom(buffer)
		if err != nil || size > dnsPacketMost {
			continue
		}
		select {
		case n.slots <- struct{}{}:
			go n.one(socket, append([]byte{}, buffer[:size]...), from)
		default:
		}
	}
}

// one answers one query and gives its room back.
func (n *names) one(socket net.PacketConn, query []byte, from net.Addr) {
	defer func() { <-n.slots }()
	udp, ok := from.(*net.UDPAddr)
	if !ok {
		return
	}
	computer, ok := netip.AddrFromSlice(udp.IP)
	if !ok {
		return
	}
	if answer := n.answerFor(query, computer.Unmap()); answer != nil {
		_, _ = socket.WriteTo(answer, from)
	}
}
