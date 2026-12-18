package protocols

import (
	"errors"
	"strings"
	"sync"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config/configtest"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// recordingApplier keeps the last settings it was given.
type recordingApplier struct {
	mu   sync.Mutex
	last map[shares.Protocol]config.ProtocolConfig
	n    int
}

func (r *recordingApplier) Apply(s map[shares.Protocol]config.ProtocolConfig) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.last, r.n = s, r.n+1
}

func newSvc() (Service, *recordingApplier) {
	a := &recordingApplier{}
	return New(configtest.New(config.Document{}), a, []int{8070}), a
}

func TestSetAppliesAndStripsUnusedFields(t *testing.T) {
	s, a := newSvc()
	err := s.Set(shares.WebDAV, config.ProtocolConfig{Enabled: true, Port: 8081, Region: "x", PassiveMin: 1})
	if err != nil {
		t.Fatal(err)
	}
	got := s.Settings()[shares.WebDAV]
	if got != (config.ProtocolConfig{Enabled: true, Port: 8081}) || a.last[shares.WebDAV] != got {
		t.Fatalf("%+v", got)
	}
	s.ApplyCurrent()
	if a.n != 2 {
		t.Fatal("ApplyCurrent")
	}
}

func TestSetRefusals(t *testing.T) {
	s, a := newSvc()
	cases := []struct {
		p    shares.Protocol
		c    config.ProtocolConfig
		want error
	}{
		{shares.HTTP, config.ProtocolConfig{Port: 1}, ErrUnknownProtocol},
		{shares.WebDAV, config.ProtocolConfig{Port: 0}, ErrInvalidPort},
		{shares.WebDAV, config.ProtocolConfig{Port: 70000}, ErrInvalidPort},
		{shares.WebDAV, config.ProtocolConfig{Port: 8070}, ErrPortTaken},
		{shares.WebDAV, config.ProtocolConfig{Port: 9000}, ErrPortTaken},
		{shares.WebDAV, config.ProtocolConfig{Port: 50050}, ErrPortTaken},
		{shares.S3, config.ProtocolConfig{Port: 9001, Region: "US EAST"}, ErrInvalidRegion},
		{shares.FTP, config.ProtocolConfig{Port: 2121, PassiveMin: 100, PassiveMax: 200}, ErrInvalidPassive},
		{shares.FTP, config.ProtocolConfig{Port: 2121, PassiveMin: 9000, PassiveMax: 9010}, ErrInvalidPassive},
		{shares.FTP, config.ProtocolConfig{Port: 50001, PassiveMin: 50000, PassiveMax: 50010}, ErrInvalidPassive},
		{shares.FTP, config.ProtocolConfig{Port: 2121, PassiveMin: 50000, PassiveMax: 50099, PublicHost: "bad host"}, ErrInvalidHost},
	}
	for _, c := range cases {
		if err := s.Set(c.p, c.c); !errors.Is(err, c.want) {
			t.Errorf("%s %+v: err = %v; want %v", c.p, c.c, err, c.want)
		}
	}
	if a.n != 0 {
		t.Fatal("refused settings were applied")
	}
}

func TestSetFTPKeepsItsFields(t *testing.T) {
	s, _ := newSvc()
	c := config.ProtocolConfig{Enabled: true, Port: 2121, PassiveMin: 40000, PassiveMax: 40010, PublicHost: "192.168.1.9"}
	if err := s.Set(shares.FTP, c); err != nil {
		t.Fatal(err)
	}
	if s.Settings()[shares.FTP] != c {
		t.Fatal("FTP fields lost")
	}
	if err := s.Set(shares.S3, config.ProtocolConfig{Port: 40005, Region: "r"}); !errors.Is(err, ErrPortTaken) {
		t.Fatal("port inside the passive range accepted")
	}
}

func TestValidators(t *testing.T) {
	if !ValidPort(1) || ValidPort(0) || ValidPort(65536) {
		t.Fatal("ValidPort")
	}
	if !ValidPassive(50000, 50999) || ValidPassive(50000, 51000) || ValidPassive(2000, 1999) || ValidPassive(80, 90) {
		t.Fatal("ValidPassive")
	}
}

func TestValidHostAndRegion(t *testing.T) {
	for _, h := range []string{"", "10.0.0.1", "board.lan", "a-b.c"} {
		if !ValidHost(h) {
			t.Errorf("%q refused", h)
		}
	}
	for _, h := range []string{"::1", "-x", "a b", "a/b", "h\u00e9llo", strings.Repeat("a", 254)} {
		if ValidHost(h) {
			t.Errorf("%q accepted", h)
		}
	}
	if !ValidRegion("eu-west-2") || ValidRegion("") || ValidRegion("EU") || ValidRegion("eu_1") || ValidRegion(strings.Repeat("a", 33)) {
		t.Fatal("ValidRegion")
	}
}

func TestValidatorsOfProtocolsAndRanges(t *testing.T) {
	if !supervised(shares.TFTP) || supervised(shares.HTTP) {
		t.Fatal("supervised")
	}
	if RangeFree(1, 3, map[int]bool{2: true}) || !RangeFree(1, 3, nil) {
		t.Fatal("RangeFree")
	}
}

func BenchmarkValidPort(b *testing.B) {
	for b.Loop() {
		_ = ValidPort(8071)
	}
}

func BenchmarkValidPassive(b *testing.B) {
	for b.Loop() {
		_ = ValidPassive(50000, 50099)
	}
}

func BenchmarkValidHost(b *testing.B) {
	for b.Loop() {
		_ = ValidHost("board.example.lan")
	}
}

func BenchmarkValidRegion(b *testing.B) {
	for b.Loop() {
		_ = ValidRegion("us-east-1")
	}
}

func BenchmarkPortsInUse(b *testing.B) {
	all := config.DefaultProtocols()
	for b.Loop() {
		_ = PortsInUse(all, shares.S3, []int{8070})
	}
}

func BenchmarkRangeFree(b *testing.B) {
	used := map[int]bool{8070: true}
	for b.Loop() {
		_ = RangeFree(50000, 50099, used)
	}
}

func BenchmarkSupervised(b *testing.B) {
	for b.Loop() {
		_ = supervised(shares.WebDAV)
	}
}
