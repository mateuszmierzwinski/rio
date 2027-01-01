package main

import (
	"bytes"
	"context"
	"errors"
	"io"
	"log"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

// air is a running firmware made an access point, and what it is told:
// every request is confirmed, what is put on the air is kept, and a test
// puts frames "from a phone" in its inbox.
type air struct {
	inbox      []packet
	asked      []uint16
	onAir      [][]byte // management frames sent
	keyFrames  [][]byte // key handshake frames sent, and to which station index
	keyTo      []byte
	kernel     [][]byte // words to the kernel: the kind first
	refuseAP   bool
	refuseNext bool // the next station is refused by the firmware
}

func (a *air) confirm(id uint16, params []byte) {
	a.inbox = append(a.inbox, packet{kind: packetBytes, bytes: message(id+1, params)})
}

func (a *air) Write(to byte, t []byte) error {
	switch to {
	case apUp, apStation, linkDown:
		a.kernel = append(a.kernel, append([]byte{to}, t...))
		return nil
	case toData:
		a.sent(t)
		return nil
	}
	id := le.Uint16(t[8:])
	a.asked = append(a.asked, id)
	switch id {
	case aicfmac.MsgAddInterface:
		a.confirm(id, []byte{0, 1})
	case aicfmac.MsgAPStart:
		a.confirm(id, []byte{boolByte(a.refuseAP), 1, 0, 9})
	case aicfmac.MsgStationAdd:
		a.confirm(id, []byte{4, boolByte(a.refuseNext), 0, 0})
		a.refuseNext = false
	default:
		a.confirm(id, []byte{0, 0, 0, 0})
	}
	return nil
}

func boolByte(b bool) byte {
	if b {
		return 1
	}
	return 0
}

// sent sorts a data unit the host wrote: a management frame or a key frame.
func (a *air) sent(unit []byte) {
	d := unit[4:]
	n := int(le.Uint16(d))
	if le.Uint16(d[26:])&0x0008 != 0 {
		a.onAir = append(a.onAir, bytes.Clone(d[28:28+n]))
		return
	}
	a.keyFrames = append(a.keyFrames, bytes.Clone(d[28:28+n]))
	a.keyTo = append(a.keyTo, d[25])
}

func (a *air) Read(time.Duration) (packet, error) {
	if len(a.inbox) == 0 {
		return packet{}, errNothingCame
	}
	p := a.inbox[0]
	a.inbox = a.inbox[1:]
	return p, nil
}

func (a *air) Close() error { return nil }

// handedUp is an 802.11 frame as the firmware hands one up from a station.
func handedUp(frame []byte, management bool) packet {
	u := make([]byte, 60)
	le.PutUint16(u, uint16(len(frame)))
	u[48], u[49], u[50] = 1<<6, 1, 4
	if management {
		u[48] |= 1 << 1
	}
	return packet{kind: packetBytes, bytes: append(u, frame...)}
}

var (
	spotAddress  = aicfmac.Address{2, 0, 0, 0, 0, 9}
	phoneAddress = aicfmac.Address{0x8a, 1, 2, 3, 4, 5}
)

// phone is a station that joins: its frames, and its side of the key handshake.
type phone struct {
	address aicfmac.Address
	shake   *wpa.Handshake
	keys    *wpa.Keys
}

func newPhone(t *testing.T, password string) *phone {
	t.Helper()
	psk, _ := wpa.PSK(password, "RIO spot")
	return &phone{address: phoneAddress, shake: wpa.NewHandshake(psk, wpa.Address(spotAddress), wpa.Address(phoneAddress), wpa.Nonce{4, 2})}
}

func (p *phone) head(subtype byte) []byte {
	h := make([]byte, 24)
	h[0] = subtype
	copy(h[4:], spotAddress[:])
	copy(h[10:], p.address[:])
	copy(h[16:], spotAddress[:])
	return h
}

func (p *phone) authenticates() packet {
	return handedUp(append(p.head(aicfmac.SubtypeAuthentication), 0, 0, 1, 0, 0, 0), true)
}

func (p *phone) associates(name string, rsn []byte) packet {
	f := append(p.head(aicfmac.SubtypeAssocRequest), 0x11, 0x04, 10, 0, 0, byte(len(name)))
	f = append(f, name...)
	f = append(f, 1, 4, 0x82, 0x84, 0x8b, 0x96)
	return handedUp(append(f, rsn...), true)
}

func (p *phone) leaves() packet {
	return handedUp(append(p.head(aicfmac.SubtypeDeauth), 3, 0), true)
}

// answers takes a key frame from the access point and gives the data frame the phone sends back.
func (p *phone) answers(t *testing.T, eapol []byte) packet {
	t.Helper()
	reply, keys, err := p.shake.Take(eapol)
	if err != nil {
		t.Fatalf("the phone refused the access point's key frame: %v", err)
	}
	if keys != nil {
		p.keys = keys
	}
	f := make([]byte, 24)
	f[0], f[1] = 0x08, 0x01
	copy(f[4:], spotAddress[:])
	copy(f[10:], p.address[:])
	copy(f[16:], spotAddress[:])
	f = append(f, 0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e)
	return handedUp(append(f, reply...), false)
}

type steadyRandom byte

func (f steadyRandom) Fill(b []byte) error {
	for i := range b {
		b[i] = byte(f) + byte(i)
	}
	return nil
}

// spot is an access point begun on the air, its clock the test's.
func spot(t *testing.T) (*hotspot, *air, *time.Time) {
	t.Helper()
	a := &air{}
	psk, _ := wpa.PSK("a good password", "RIO spot")
	now := time.Unix(1000, 0)
	h := &hotspot{
		m: &messenger{dev: a}, psk: psk, random: steadyRandom(7), note: func(string, ...any) {}, now: func() time.Time { return now },
		ap:      aicfmac.AccessPoint{SSID: "RIO spot", Address: spotAddress, Channel: 6},
		clients: map[aicfmac.Address]*client{},
	}
	if err := h.begin(0); err != nil {
		t.Fatal(err)
	}
	return h, a, &now
}

// turn lets the access point read everything that came and answer it.
func turn(h *hotspot) {
	for {
		if err := h.m.take(0); err != nil {
			break // nothing more came
		}
	}
	h.frames()
	h.messages()
	h.handshakes()
}

func TestTheAdapterIsMadeAnAccessPointAndTheKernelTold(t *testing.T) {
	h, a, _ := spot(t)
	want := []uint16{aicfmac.MsgRemoveInterface, aicfmac.MsgAddInterface, aicfmac.MsgSetBeacon, aicfmac.MsgAPStart, aicfmac.MsgKeyAdd}
	if len(a.asked) != len(want) {
		t.Fatalf("asked %04x", a.asked)
	}
	for i := range want {
		if a.asked[i] != want[i] {
			t.Fatalf("asked %04x, wanted %04x", a.asked, want)
		}
	}
	if len(a.kernel) != 1 || !bytes.Equal(a.kernel[0], append([]byte{apUp, 1, 9}, spotAddress[:]...)) {
		t.Fatalf("the kernel was told % x", a.kernel)
	}
	if h.ap.Interface != 1 || h.broadcast != 9 || h.group == (wpa.Key{}) {
		t.Fatalf("%+v", h)
	}
}

func TestAPhoneJoinsWithTheRightPassword(t *testing.T) {
	h, a, _ := spot(t)
	p := newPhone(t, "a good password")
	a.inbox = append(a.inbox, p.authenticates())
	turn(h)
	if len(a.onAir) != 1 || a.onAir[0][0] != aicfmac.SubtypeAuthentication || !bytes.Equal(a.onAir[0][24:], []byte{0, 0, 2, 0, 0, 0}) {
		t.Fatalf("the authentication's answer: % x", a.onAir)
	}
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	if len(a.onAir) != 2 || a.onAir[1][0] != aicfmac.SubtypeAssocResponse || le.Uint16(a.onAir[1][26:]) != 0 || le.Uint16(a.onAir[1][28:]) != 0xc001 {
		t.Fatalf("the association's answer: % x", a.onAir[1:])
	}
	if !bytes.Equal(a.kernel[1], append([]byte{apStation, 1, 4}, phoneAddress[:]...)) || len(a.keyFrames) != 1 || a.keyTo[0] != 4 {
		t.Fatalf("kernel % x, key frames %d", a.kernel[1:], len(a.keyFrames))
	}
	a.inbox = append(a.inbox, p.answers(t, a.keyFrames[0])) // the second message
	turn(h)
	if len(a.keyFrames) != 2 || h.joined() != 0 {
		t.Fatalf("after the second message: %d key frames, %d joined", len(a.keyFrames), h.joined())
	}
	a.inbox = append(a.inbox, p.answers(t, a.keyFrames[1])) // the fourth
	turn(h)
	c := h.clients[phoneAddress]
	if h.joined() != 1 || !c.open || p.keys == nil || *p.keys.Pairwise != c.shake.PairwiseKey() || p.keys.Group != h.group {
		t.Fatalf("joined %d; the two sides' keys differ or are missing", h.joined())
	}
	tail := a.asked[len(a.asked)-2:]
	if tail[0] != aicfmac.MsgKeyAdd || tail[1] != aicfmac.MsgControlPort {
		t.Fatalf("after the handshake the firmware was asked %04x", tail)
	}
}

func TestAPhoneWithTheWrongPasswordIsSentAway(t *testing.T) {
	h, a, _ := spot(t)
	p := newPhone(t, "a wrong password")
	a.inbox = append(a.inbox, p.authenticates(), p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	second := p.answers(t, a.keyFrames[0])
	for i := 0; i < wrongKeysMost; i++ {
		a.inbox = append(a.inbox, second)
		turn(h)
	}
	last := a.onAir[len(a.onAir)-1]
	if len(h.clients) != 0 || last[0] != aicfmac.SubtypeDeauth || h.joined() != 0 {
		t.Fatalf("%d stations, last frame % x", len(h.clients), last[:1])
	}
	if !bytes.Equal(a.kernel[len(a.kernel)-1], append([]byte{apStation, 0, 4}, phoneAddress[:]...)) {
		t.Fatalf("the kernel was not told it left: % x", a.kernel)
	}
}

func TestStationsThatMayNotJoinAreRefused(t *testing.T) {
	h, a, _ := spot(t)
	p := newPhone(t, "a good password")
	a.inbox = append(a.inbox, p.associates("Another network", wpa.RSNElement))
	turn(h)
	if le.Uint16(a.onAir[0][26:]) != aicfmac.StatusRefused || len(h.clients) != 0 {
		t.Fatalf("another network's name: status %d", le.Uint16(a.onAir[0][26:]))
	}
	a.inbox = append(a.inbox, p.associates("RIO spot", nil)) // it names no guard: an open or WEP station
	turn(h)
	if le.Uint16(a.onAir[1][26:]) != aicfmac.StatusBadKeyManagement || len(h.clients) != 0 {
		t.Fatalf("no RSN element: status %d", le.Uint16(a.onAir[1][26:]))
	}
	a.refuseNext = true
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	if le.Uint16(a.onAir[2][26:]) != aicfmac.StatusTooManyStations || len(h.clients) != 0 || len(a.keyFrames) != 0 {
		t.Fatalf("the firmware had no room: status %d", le.Uint16(a.onAir[2][26:]))
	}
	for i := 0; i < stationsMost; i++ {
		h.clients[aicfmac.Address{9, byte(i)}] = &client{aid: uint16(i + 1)}
	}
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	if le.Uint16(a.onAir[3][26:]) != aicfmac.StatusTooManyStations {
		t.Fatalf("a ninth station: status %d", le.Uint16(a.onAir[3][26:]))
	}
	if h.freeNumber() != stationsMost+1 {
		t.Fatalf("the next free number is %d", h.freeNumber())
	}
}

func TestAStationThatNeverAnswersIsAskedAgainAndThenSentAway(t *testing.T) {
	h, a, now := spot(t)
	p := newPhone(t, "a good password")
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	for i := 1; i < handshakeTries; i++ {
		*now = now.Add(handshakeAgain)
		turn(h)
		if len(a.keyFrames) != i+1 {
			t.Fatalf("after %d waits %d first messages went", i, len(a.keyFrames))
		}
	}
	turn(h) // no time passed: nothing more
	if len(a.keyFrames) != handshakeTries {
		t.Fatal("a first message went before its time")
	}
	*now = now.Add(handshakeAgain)
	turn(h)
	if len(h.clients) != 0 || a.onAir[len(a.onAir)-1][0] != aicfmac.SubtypeDeauth {
		t.Fatal("a station that never answered is still here")
	}
}

func TestStationsThatLeaveOrAreLostAreForgotten(t *testing.T) {
	h, a, _ := spot(t)
	p := newPhone(t, "a good password")
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	a.inbox = append(a.inbox, p.leaves())
	turn(h)
	if len(h.clients) != 0 || a.asked[len(a.asked)-1] != aicfmac.MsgStationDelete {
		t.Fatalf("it left and is still here; last asked %04x", a.asked[len(a.asked)-1])
	}
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	lost := append([]byte{4, 1}, phoneAddress[:]...)
	a.inbox = append(a.inbox, packet{kind: packetBytes, bytes: message(aicfmac.MsgStationLost, lost)},
		packet{kind: packetBytes, bytes: message(aicfmac.MsgSleepChanged, []byte{4, 1})})
	turn(h)
	if len(h.clients) != 0 || len(h.m.kept) != 0 {
		t.Fatal("a station the firmware lost is still here, or its notice was kept")
	}
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement), p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	if len(h.clients) != 1 || h.clients[phoneAddress].aid != 1 {
		t.Fatalf("a station that joined twice is here %d times", len(h.clients))
	}
}

func TestEndingSendsEverybodyAwayAndMakesTheAdapterAStationAgain(t *testing.T) {
	h, a, _ := spot(t)
	p := newPhone(t, "a good password")
	a.inbox = append(a.inbox, p.associates("RIO spot", wpa.RSNElement))
	turn(h)
	station, err := h.end()
	if err != nil || station != 1 || len(h.clients) != 0 {
		t.Fatalf("%d %v", station, err)
	}
	tail := a.asked[len(a.asked)-4:]
	want := []uint16{aicfmac.MsgStationDelete, aicfmac.MsgAPStop, aicfmac.MsgRemoveInterface, aicfmac.MsgAddInterface}
	for i := range want {
		if tail[i] != want[i] {
			t.Fatalf("asked %04x at the end, wanted %04x", tail, want)
		}
	}
	if a.kernel[len(a.kernel)-1][0] != linkDown {
		t.Fatalf("the kernel was not told the network ended: % x", a.kernel)
	}
}

func TestAnAdapterThatWillNotBeAnAccessPointIsAFault(t *testing.T) {
	a := &air{refuseAP: true}
	h := &hotspot{m: &messenger{dev: a}, random: steadyRandom(1), ap: aicfmac.AccessPoint{SSID: "RIO spot", Channel: 6}, clients: map[aicfmac.Address]*client{}}
	if err := h.begin(0); !errors.Is(err, errAPRefused) {
		t.Fatalf("%v", err)
	}
	if len(a.kernel) != 0 {
		t.Fatal("the kernel was told of an access point that is none")
	}
}

// spotKeys keeps one network's key.
type spotKeys struct{ psk [32]byte }

func (k spotKeys) Save(string, [32]byte) error { return nil }

func (k spotKeys) Load(ssid string) ([32]byte, error) {
	if ssid != "RIO spot" {
		return [32]byte{}, errNoKey
	}
	return k.psk, nil
}

// changingDesk gives settings that change after some looks.
type changingDesk struct {
	told   settings
	looks  int
	after  int
	posted []status
}

func (d *changingDesk) Settings() settings { return d.told }
func (d *changingDesk) Changed() bool      { d.looks++; return d.looks > d.after }
func (d *changingDesk) ScanAsked() bool    { return false }
func (d *changingDesk) Post(s status)      { d.posted = append(d.posted, s) }

func TestTheServiceOffersTheHotspotItsSettingsAskForAndEndsItWhenTheyChange(t *testing.T) {
	a := &air{}
	psk, _ := wpa.PSK("a good password", "RIO spot")
	desk := &changingDesk{told: settings{hotspot: true, hotspotName: "RIO spot", hotspotChannel: 11}, after: 3}
	changes := 0
	s := &service{dev: a, keys: spotKeys{psk}, random: steadyRandom(3), logger: log.New(io.Discard, "", 0), desk: desk,
		told: desk.told, st: &station{m: &messenger{dev: a}, b: aicfmac.Bringup{Address: spotAddress}}, afterHotspot: func() { changes++ }}
	if err := s.follow(context.Background(), 0); !errors.Is(err, errToldAnew) {
		t.Fatalf("%v", err)
	}
	if changes != 2 || s.spot != nil || s.st == nil || s.st.b.Interface != 1 {
		t.Fatalf("changes %d, station %+v", changes, s.st)
	}
	shown := desk.posted[0]
	if shown.state != stateHotspot || shown.network != "RIO spot" || shown.channel != 11 || shown.stations != 0 {
		t.Fatalf("posted %+v", shown)
	}
	if text := formatStatus(shown); !bytes.Contains([]byte(text), []byte("state=hotspot\n")) || !bytes.Contains([]byte(text), []byte("stations=0\n")) {
		t.Fatalf("the status file:\n%s", text)
	}
}

func TestAHotspotWithNoPasswordKeptWaitsAndSaysSo(t *testing.T) {
	a := &air{}
	desk := &changingDesk{told: settings{hotspot: true, hotspotName: "Nameless"}}
	s := &service{dev: a, keys: spotKeys{}, logger: log.New(io.Discard, "", 0), desk: desk, told: desk.told,
		st: &station{m: &messenger{dev: a}, b: aicfmac.Bringup{Address: spotAddress}}}
	if err := s.follow(context.Background(), 0); !errors.Is(err, errToldAnew) {
		t.Fatalf("%v", err)
	}
	if len(a.asked) != 0 || desk.posted[0].state != stateHotspotNoKey {
		t.Fatalf("asked %04x, posted %+v", a.asked, desk.posted)
	}
}

func TestTheHotspotsSettingsAreRead(t *testing.T) {
	s := parseSettings("hotspot=on\nhotspot_name=RIO spot\nhotspot_channel=11\n")
	if !s.hotspot || s.hotspotName != "RIO spot" || s.hotspotChannel != 11 {
		t.Fatalf("%+v", s)
	}
	for _, bad := range []string{"0", "14", "six", "-1", ""} {
		if hotspotChannel(bad) != 0 {
			t.Errorf("channel %q was taken", bad)
		}
	}
	if parseSettings("hotspot=yes\n").hotspot {
		t.Fatal("only \"on\" is on")
	}
}

func TestAnOpenHotspotLetsAStationInWithNoKeysAndTheGateIsSet(t *testing.T) {
	a := &air{}
	h := &hotspot{m: &messenger{dev: a}, random: steadyRandom(1), note: func(string, ...any) {}, now: time.Now,
		ap: aicfmac.AccessPoint{SSID: "RIO spot", Address: spotAddress, Channel: 6, Open: true}, clients: map[aicfmac.Address]*client{}}
	if err := h.begin(0); err != nil {
		t.Fatal(err)
	}
	for _, id := range a.asked {
		if id == aicfmac.MsgKeyAdd {
			t.Fatal("an open network was given a key")
		}
	}
	p := newPhone(t, "no password")
	a.inbox = append(a.inbox, p.associates("RIO spot", nil))
	turn(h)
	if h.joined() != 1 || len(a.keyFrames) != 0 || a.asked[len(a.asked)-1] != aicfmac.MsgControlPort {
		t.Fatalf("joined %d, key frames %d, last asked %04x", h.joined(), len(a.keyFrames), a.asked[len(a.asked)-1])
	}
	var gates []bool
	desk := &changingDesk{told: settings{hotspot: true, hotspotName: "RIO spot", hotspotOpen: true}, after: 2}
	s := &service{dev: a, keys: spotKeys{}, random: steadyRandom(3), logger: log.New(io.Discard, "", 0), desk: desk, told: desk.told,
		st: &station{m: &messenger{dev: &air{}}, b: aicfmac.Bringup{Address: spotAddress}}, gate: func(on bool) { gates = append(gates, on) }}
	if err := s.follow(context.Background(), 0); !errors.Is(err, errToldAnew) {
		t.Fatalf("%v", err)
	}
	if len(gates) != 2 || !gates[0] || gates[1] {
		t.Fatalf("the gate was told %v", gates)
	}
	if !parseSettings("hotspot_guard=portal\n").hotspotOpen || parseSettings("hotspot_guard=wpa2\n").hotspotOpen {
		t.Fatal("the guard's setting")
	}
}
