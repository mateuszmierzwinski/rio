package main

import (
	"errors"
	"net"
	"net/netip"
	"os"
	"time"
)

// procGate is the kernel's gate as its file: read for how it stands, written to let a computer through.
type procGate struct {
	path string
}

// State reads the file; a file that cannot be read is a gate that is off.
func (p procGate) State() gateState {
	text, err := os.ReadFile(p.path)
	if err != nil {
		return gateState{}
	}
	return parseGate(string(text))
}

// Admit writes "admit <address>".
func (p procGate) Admit(computer netip.Addr) error {
	if err := os.WriteFile(p.path, []byte("admit "+computer.String()+"\n"), 0o600); err != nil {
		return errors.Join(errGateRefused, err)
	}
	return nil
}

// fileResolver asks the name service resolv.conf names, over UDP.
type fileResolver struct {
	resolvConf string
	gate       gate
}

// Resolve sends the query to the network's own name service and gives what it answers.
func (f fileResolver) Resolve(query []byte) ([]byte, error) {
	text, _ := os.ReadFile(f.resolvConf)
	server := upstreamOf(string(text), f.gate.State().address)
	if server == "" {
		return nil, errNotAQuery
	}
	conn, err := net.DialTimeout("udp", server, upstreamWait)
	if err != nil {
		return nil, err
	}
	defer func() { _ = conn.Close() }()
	_ = conn.SetDeadline(time.Now().Add(upstreamWait))
	if _, err := conn.Write(query); err != nil {
		return nil, err
	}
	answer := make([]byte, 4096)
	n, err := conn.Read(answer)
	return answer[:n], err
}

// fileWords reads the owner's own words for the page; no file is no words.
type fileWords struct {
	path string
}

func (f fileWords) Read() string {
	text, _ := os.ReadFile(f.path)
	return string(text)
}
