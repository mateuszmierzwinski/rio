package sntp

import (
	"errors"
	"testing"
	"time"
)

// reply builds a server packet answering req, received at t2 and sent at t3.
func reply(req []byte, t2, t3 time.Time, stratum byte) []byte {
	p := make([]byte, PacketSize)
	p[offMode] = versionFour<<3 | modeServer
	p[offStratum] = stratum
	copy(p[offOriginate:], req[offTransmit:offTransmit+8])
	putTimestamp(p[offReceive:], t2)
	putTimestamp(p[offTransmit:], t3)
	return p
}

func TestParseCorrectsForTheRoundTrip(t *testing.T) {
	sent := time.Unix(1000, 0) // the board's 1970 clock
	server := time.Date(2026, 11, 3, 10, 0, 0, 0, time.UTC)
	req := Request(sent)
	got, err := Parse(reply(req, server, server.Add(time.Millisecond), 2), sent, sent.Add(21*time.Millisecond))
	if err != nil {
		t.Fatal(err)
	}
	if d := got.RoundTrip - 20*time.Millisecond; d > time.Microsecond || d < -time.Microsecond || got.Stratum != 2 {
		t.Fatalf("%+v", got)
	}
	want := server.Add(11 * time.Millisecond)
	if d := got.Now.Sub(want); d > time.Microsecond || d < -time.Microsecond {
		t.Fatalf("now %v, want %v", got.Now, want)
	}
}

func TestParseRefuses(t *testing.T) {
	sent := time.Unix(1000, 0)
	now := time.Date(2026, 11, 3, 10, 0, 0, 0, time.UTC)
	req := Request(sent)
	good := reply(req, now, now, 2)
	cases := map[string]struct {
		pkt  []byte
		want error
	}{
		"short":           {good[:40], ErrShort},
		"client mode":     {func() []byte { p := append([]byte{}, good...); p[0] = 0x23; return p }(), ErrNotServer},
		"kiss of death":   {reply(req, now, now, 0), ErrKissOfDeath},
		"unsynchronised":  {reply(req, now, now, 16), ErrUnsynced},
		"leap 3":          {func() []byte { p := append([]byte{}, good...); p[0] |= 0xc0; return p }(), ErrUnsynced},
		"not our request": {reply(Request(sent.Add(time.Second)), now, now, 2), ErrNotOurs},
		"before 2020":     {reply(req, time.Unix(1000, 0), time.Unix(1000, 0), 2), ErrImplausible},
	}
	for name, c := range cases {
		if _, err := Parse(c.pkt, sent, sent); !errors.Is(err, c.want) {
			t.Errorf("%s: %v, want %v", name, err, c.want)
		}
	}
}

func TestRequestShape(t *testing.T) {
	r := Request(time.Unix(1700000000, 500000000))
	if len(r) != PacketSize || r[0] != 0x23 {
		t.Fatalf("%x", r[:4])
	}
	if !timestampEqual(r[offTransmit:], time.Unix(1700000000, 500000000)) {
		t.Fatal("transmit timestamp")
	}
}

func TestTimestampRoundTrip(t *testing.T) {
	in := time.Date(2026, 1, 2, 3, 4, 5, 123456789, time.UTC)
	b := make([]byte, 8)
	putTimestamp(b, in)
	if d := timestampAt(b).Sub(in); d > time.Nanosecond || d < -time.Nanosecond {
		t.Fatalf("drift %v", d)
	}
}

func BenchmarkRequest(b *testing.B) {
	now := time.Now()
	for b.Loop() {
		_ = Request(now)
	}
}

func BenchmarkParse(b *testing.B) {
	sent := time.Unix(1000, 0)
	now := time.Date(2026, 11, 3, 10, 0, 0, 0, time.UTC)
	p := reply(Request(sent), now, now, 2)
	for b.Loop() {
		_, _ = Parse(p, sent, sent)
	}
}

func BenchmarkCheckHeader(b *testing.B) {
	p := reply(Request(time.Unix(1000, 0)), time.Now(), time.Now(), 2)
	for b.Loop() {
		_ = checkHeader(p)
	}
}

func BenchmarkPutTimestamp(b *testing.B) {
	buf := make([]byte, 8)
	now := time.Now()
	for b.Loop() {
		putTimestamp(buf, now)
	}
}

func BenchmarkTimestampAt(b *testing.B) {
	buf := make([]byte, 8)
	putTimestamp(buf, time.Now())
	for b.Loop() {
		_ = timestampAt(buf)
	}
}

func BenchmarkTimestampEqual(b *testing.B) {
	buf := make([]byte, 8)
	now := time.Now()
	putTimestamp(buf, now)
	for b.Loop() {
		_ = timestampEqual(buf, now)
	}
}
