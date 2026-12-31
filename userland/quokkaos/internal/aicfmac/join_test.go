package aicfmac

import (
	"bytes"
	"errors"
	"testing"
)

func TestConnect(t *testing.T) {
	n := Network{SSID: "Home net", BSSID: Address{1, 2, 3, 4, 5, 6}, MHz: 5220, Band: Band5G}
	r := Connect(2, n, []byte{0x30, 2, 1, 0})
	p := r[16:]
	if len(p) != 320 || le.Uint16(r[8:]) != MsgConnect || le.Uint16(r[10:]) != 6 {
		t.Fatalf("%d bytes to task %d", len(p), le.Uint16(r[10:]))
	}
	if p[0] != 8 || string(p[1:9]) != "Home net" || p[34] != 1 || p[39] != 6 || le.Uint16(p[40:]) != 5220 || p[42] != Band5G {
		t.Fatalf("who: % x", p[:44])
	}
	if le.Uint32(p[48:]) != 9 || p[52] != 0x88 || p[53] != 0x8e || le.Uint16(p[54:]) != 4 || p[59] != 0 || p[61] != 2 || p[64] != 0x30 {
		t.Fatalf("how: % x", p[48:68])
	}
	long := Connect(0, Network{SSID: string(make([]byte, 40))}, make([]byte, 300))[16:]
	if long[0] != 32 || le.Uint16(long[54:]) != 256 {
		t.Fatalf("an over-long name and elements: %d %d", long[0], le.Uint16(long[54:]))
	}
}

func TestParseConnected(t *testing.T) {
	p := make([]byte, 20)
	copy(p[2:], []byte{9, 8, 7, 6, 5, 4})
	p[10], p[11], p[12] = 5, 1, 1
	c, err := ParseConnected(p)
	if err != nil || c.Status != 0 || c.BSSID != (Address{9, 8, 7, 6, 5, 4}) || c.Station != 5 || c.ChannelIndex != 1 || !c.QoS {
		t.Fatalf("%+v %v", c, err)
	}
	p[0] = 15
	if c, _ := ParseConnected(p); c.Status != 15 {
		t.Fatalf("status %d", c.Status)
	}
	if _, err := ParseConnected(p[:12]); !errors.Is(err, ErrShortAnswer) {
		t.Fatalf("a short one: %v", err)
	}
}

func TestKeysAndThePort(t *testing.T) {
	key := [16]byte{1, 2, 3}
	p := PairwiseKey(2, 5, key)[16:]
	if len(p) != 44 || p[0] != 0 || p[1] != 5 || p[4] != 16 || p[8] != 1 || p[40] != 2 || p[41] != 2 || p[43] != 1 {
		t.Fatalf("pairwise % x", p)
	}
	g := GroupKey(2, 1, key)[16:]
	if g[0] != 1 || g[1] != 0xff || g[43] != 0 || g[10] != 3 {
		t.Fatalf("group % x", g)
	}
	if o := OpenPort(5); le.Uint16(o[8:]) != MsgControlPort || o[16] != 5 || o[17] != 1 {
		t.Fatalf("port % x", o)
	}
	if d := Disconnect(2); le.Uint16(d[8:]) != MsgDisconnect || d[16] != 3 || d[18] != 2 || len(d) != 20 {
		t.Fatalf("disconnect % x", d)
	}
}

func TestDataUnit(t *testing.T) {
	o := Outgoing{To: Address{1}, From: Address{2}, EtherType: 0x0800, Payload: []byte{9, 9, 9}, Interface: 1, Station: 4, QoS: true}
	u := DataUnit(o)
	if len(u) != 35 || le.Uint16(u) != 35 || u[2] != 1 || le.Uint16(u[4:]) != 3 || le.Uint32(u[8:]) != 0 {
		t.Fatalf("% x", u)
	}
	if u[12] != 1 || u[18] != 2 || u[24] != 0x08 || u[25] != 0 || u[26] != 1 || u[27] != 0 || u[28] != 1 || u[29] != 4 || u[32] != 9 {
		t.Fatalf("the description: % x", u[4:])
	}
	o.Confirm, o.EtherType = 1, EtherTypeEAPOL
	c := DataUnit(o)
	if len(c) != 36 || le.Uint16(c) != 36 || le.Uint16(c[4:]) != 3 || le.Uint32(c[8:]) != 0x80000000 || c[24] != 0x88 || c[26] != 3 || c[27] != 7 {
		t.Fatalf("a confirmed one: % x", c)
	}
	o.QoS, o.Confirm = false, 0
	if p := DataUnit(o); p[27] != 0xff {
		t.Fatalf("no QoS: tid %x", p[27])
	}
}

// received is a data unit as the firmware gives one: its head, then an 802.11 frame.
func received(control0, control1 byte, afterAddresses []byte) []byte {
	frame := make([]byte, 24)
	frame[0], frame[1] = control0, control1
	copy(frame[4:], []byte{2, 2, 2, 2, 2, 2})  // to: this station
	copy(frame[10:], []byte{3, 3, 3, 3, 3, 3}) // the access point
	copy(frame[16:], []byte{4, 4, 4, 4, 4, 4}) // from: who sent it
	frame = append(frame, afterAddresses...)
	u := make([]byte, rxHead)
	le.PutUint16(u, uint16(len(frame)))
	u[48], u[50] = rxFlagUpload, 6
	return append(u, frame...)
}

var snap = []byte{0xaa, 0xaa, 3, 0, 0, 0}

func TestDataFrame(t *testing.T) {
	body := append(append(bytes.Clone(snap), 0x88, 0x8e), 7, 7, 7)
	plain, ok := DataFrame(append(received(0x08, flagFromDS, body), 0xee, 0xee)) // bytes after the frame are not its
	if !ok || plain.EtherType != EtherTypeEAPOL || plain.To[0] != 2 || plain.From[0] != 4 || plain.Station != 6 || !bytes.Equal(plain.Payload, []byte{7, 7, 7}) {
		t.Fatalf("%+v %v", plain, ok)
	}
	qos := append([]byte{0, 0}, append(make([]byte, ccmpHeaderBytes), body...)...)
	if in, ok := DataFrame(received(0x88, flagFromDS|flagProtected, qos)); !ok || in.EtherType != EtherTypeEAPOL || len(in.Payload) != 3 {
		t.Fatalf("a ciphered QoS frame: %+v %v", in, ok)
	}
	htc := append([]byte{0, 0, 1, 2, 3, 4}, body...)
	if in, ok := DataFrame(received(0x88, flagFromDS|flagOrder, htc)); !ok || len(in.Payload) != 3 {
		t.Fatalf("a QoS frame with a control field: %+v %v", in, ok)
	}
}

func TestDataFrameRefusesWhatIsNotOne(t *testing.T) {
	body := append(append(bytes.Clone(snap), 0x08, 0x00), 1)
	notForHost := received(0x08, flagFromDS, body)
	notForHost[48] = 0
	message := received(0x08, flagFromDS, body)
	message[2] = 0x11
	for name, u := range map[string][]byte{
		"not for the host":   notForHost,
		"a message":          message,
		"a beacon":           received(0x80, 0, body),
		"a frame of no data": received(0x48, flagFromDS, body),
		"to the network":     received(0x08, flagToDS, body),
		"several in one":     received(0x88, flagFromDS, append([]byte{qosAMSDU, 0}, body...)),
		"no SNAP head":       received(0x08, flagFromDS, []byte{1, 2, 3, 4, 5, 6, 7, 8, 9}),
		"cut in the head":    received(0x88, flagFromDS|flagProtected, []byte{0, 0, 1, 2}),
		"a scrap":            {1, 2, 3},
	} {
		if in, ok := DataFrame(u); ok {
			t.Errorf("%s was taken: %+v", name, in)
		}
	}
	if IsData([]byte{0, 0, 0x11, 0}) || !IsData([]byte{0, 0, 0, 0}) || IsData(nil) {
		t.Error("which transfers are data")
	}
}

func BenchmarkConnect(b *testing.B) {
	n := Network{SSID: "Home net", MHz: 2412}
	for b.Loop() {
		Connect(0, n, []byte{0x30, 2, 1, 0})
	}
}

func BenchmarkDataUnit(b *testing.B) {
	o := Outgoing{EtherType: EtherTypeEAPOL, Payload: make([]byte, 121), Confirm: 1}
	for b.Loop() {
		DataUnit(o)
	}
}

func BenchmarkDataFrame(b *testing.B) {
	u := received(0x88, flagFromDS|flagProtected, append(make([]byte, 10), append(bytes.Clone(snap), 0x88, 0x8e, 1, 2, 3)...))
	for b.Loop() {
		DataFrame(u)
	}
}

func BenchmarkKeysAndPort(b *testing.B) {
	for b.Loop() {
		PairwiseKey(0, 1, [16]byte{})
		GroupKey(0, 1, [16]byte{})
		OpenPort(1)
		Disconnect(0)
		_, _ = ParseConnected(make([]byte, 13))
		IsData([]byte{0, 0, 0, 0})
	}
}
