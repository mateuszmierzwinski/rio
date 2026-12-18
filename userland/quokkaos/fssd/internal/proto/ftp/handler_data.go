package ftp

import (
	"fmt"
	"net"
	"strconv"
	"strings"
)

// pasvCmd opens a passive listener and advertises it (227). PASV speaks
// IPv4 only; a client on IPv6 is told to use EPSV.
type pasvCmd struct{}

func (pasvCmd) handle(s *session, _ string) {
	if s.epsvAll {
		s.reply(503, msgEPSVAll)
		return
	}
	ip := s.advertisedIP()
	if ip == nil {
		s.reply(425, msgUseEPSV)
		return
	}
	if p, ok := s.openPassive(); ok {
		s.reply(227, formatPASV(ip, p.port()))
	}
}

// advertisedIP is the IPv4 address a 227 names: PublicHost, else the
// address the client reached us on.
func (s *session) advertisedIP() net.IP {
	if s.publicIP != nil {
		return s.publicIP
	}
	return s.local.To4()
}

// openPassive listens for the data connection on the control connection's
// own local address and makes it the session's prepared data connection,
// replying 425 itself when no port is free.
func (s *session) openPassive() (*passiveOpener, bool) {
	ln, err := listenPassive(s.local, s.cfg.PassiveMin, s.cfg.PassiveMax)
	if err != nil {
		s.log.Warn("ftp: no passive port available")
		s.reply(425, msgNoPassive)
		return nil, false
	}
	p := &passiveOpener{ln: ln, peer: s.peer, timeout: s.cfg.DataTimeout, log: s.log}
	s.setData(p)
	return p, true
}

// epsvCmd is extended passive mode (RFC 2428): no address in the reply, so
// it works over IPv6 and through NAT. "EPSV ALL" locks the session to it.
type epsvCmd struct{}

func (epsvCmd) handle(s *session, arg string) {
	family := addressFamily(s.local)
	switch strings.ToUpper(arg) {
	case "":
	case "ALL":
		s.epsvAll = true
		s.reply(200, msgEPSVAllOK)
		return
	case strconv.Itoa(family):
	default:
		s.reply(522, fmt.Sprintf(msgNetProto, family))
		return
	}
	if p, ok := s.openPassive(); ok {
		s.reply(229, formatEPSV(p.port()))
	}
}

// activeCmd is PORT (or EPRT when extended): refused unless Config enables
// active mode, and then only to the client's own address on an
// unprivileged port, so the server cannot be bounced at a third party.
type activeCmd struct{ extended bool }

func (a activeCmd) handle(s *session, arg string) {
	if !s.cfg.AllowActive {
		s.reply(502, msgActiveOff)
		return
	}
	if s.epsvAll {
		s.reply(503, msgEPSVAll)
		return
	}
	addr, err := a.parse(arg)
	if err != nil {
		s.reply(501, msgArgSyntax)
		return
	}
	if checkActiveTarget(addr, s.peer) != nil {
		s.log.Warn("ftp: active-mode address refused (bounce)", "from", ipKey(s.peer))
		s.reply(500, msgIllegalPort)
		return
	}
	s.setData(&activeOpener{addr: addr.String(), timeout: s.cfg.DataTimeout})
	s.reply(200, msgOK)
}

// parse reads the argument in the command's own syntax.
func (a activeCmd) parse(arg string) (*net.TCPAddr, error) {
	if a.extended {
		return parseEPRT(arg)
	}
	return parsePORT(arg)
}
