package aicfmac

import (
	"bytes"
	"testing"
)

var (
	home    = AccessPoint{SSID: "RIO", Address: Address{2, 0x11, 0x22, 0x33, 0x44, 0x55}, Channel: 6, Interface: 1}
	phone   = Address{0x8a, 1, 2, 3, 4, 5}
	everone = Address{0xff, 0xff, 0xff, 0xff, 0xff, 0xff}
)

// params is a request's parameters: what follows its 16-byte head.
func params(request []byte) []byte { return request[headBytes:] }

// received wraps an 802.11 frame as the firmware hands one up: its own head first.
func handedUp(frame []byte, flags byte) []byte {
	t := make([]byte, rxHead+len(frame))
	le.PutUint16(t, uint16(len(frame)))
	t[2], t[48], t[49], t[50] = dataType, flags|rxFlagUpload, home.Interface, 3
	copy(t[rxHead:], frame)
	return t
}

func TestTheBeaconNamesTheNetworkItsChannelAndItsGuard(t *testing.T) {
	beacon, mapAt := home.Beacon()
	if beacon[0] != SubtypeBeacon || !bytes.Equal(beacon[4:10], everone[:]) || !bytes.Equal(beacon[10:16], home.Address[:]) || !bytes.Equal(beacon[16:22], home.Address[:]) {
		t.Fatalf("head: % x", beacon[:24])
	}
	if le.Uint16(beacon[32:]) != 100 || le.Uint16(beacon[34:]) != 0x0411 {
		t.Fatalf("interval %d, capability %#x", le.Uint16(beacon[32:]), le.Uint16(beacon[34:]))
	}
	if !bytes.Equal(beacon[36:41], []byte{0, 3, 'R', 'I', 'O'}) {
		t.Fatalf("the name: % x", beacon[36:41])
	}
	if !bytes.Equal(beacon[mapAt:mapAt+6], []byte{5, 4, 0, 1, 0, 0}) || !bytes.Equal(beacon[mapAt-3:mapAt], []byte{3, 1, 6}) {
		t.Fatalf("the channel and the traffic map at %d: % x", mapAt, beacon[mapAt-3:mapAt+6])
	}
	if !bytes.HasSuffix(beacon, rsnElement) || len(beacon) > beaconMost {
		t.Fatalf("no RSN element at the end, or too long (%d)", len(beacon))
	}
	found := map[byte]bool{}
	elementsOf(beacon[36:], func(id byte, _ []byte) { found[id] = true })
	for _, id := range []byte{elementSSID, elementRates, elementChannel, elementTIM, elementERP, elementMoreRate, elementRSN} {
		if !found[id] {
			t.Errorf("element %d is not in the beacon", id)
		}
	}
}

func TestTheBeaconIsGivenWholeAndALongOneNotAtAll(t *testing.T) {
	beacon, _ := home.Beacon()
	p := params(SetBeacon(1, beacon))
	if len(p) != 516 || p[0] != 1 || int(le.Uint16(p[2:])) != len(beacon) || !bytes.Equal(p[4:4+len(beacon)], beacon) {
		t.Fatalf("%d bytes, length field %d", len(p), le.Uint16(p[2:]))
	}
	if SetBeacon(1, make([]byte, 513)) != nil {
		t.Fatal("a beacon longer than the message holds was sent")
	}
}

func TestStartSaysTheChannelTheBeaconsPartsAndWhoseTheHandshakeIs(t *testing.T) {
	beacon, mapAt := home.Beacon()
	p := params(home.Start())
	if len(p) != 52 || p[0] != 4 || !bytes.Equal(p[1:5], []byte{0x82, 0x84, 0x8b, 0x96}) {
		t.Fatalf("%d bytes, basic rates % x", len(p), p[:13])
	}
	if le.Uint16(p[14:]) != 2437 || p[16] != 0 || le.Uint32(p[20:]) != 2437 || p[28] != 0 || le.Uint32(p[32:]) != 0 {
		t.Fatalf("channel: % x", p[14:36])
	}
	if int(le.Uint16(p[36:])) != len(beacon) || int(le.Uint16(p[38:])) != mapAt || le.Uint16(p[40:]) != 100 {
		t.Fatalf("beacon parts: % x", p[36:42])
	}
	if le.Uint32(p[44:]) != 0x09 || p[48] != 0x88 || p[49] != 0x8e || p[50] != 6 || p[51] != 1 {
		t.Fatalf("flags and the rest: % x", p[44:])
	}
}

func TestTheStartsAnswerAndTheSmallMessagesAround(t *testing.T) {
	if s, err := ParseStarted([]byte{0, 1, 2, 9}); err != nil || s.Status != 0 || s.ChannelIndex != 2 || s.Broadcast != 9 {
		t.Fatalf("%+v %v", s, err)
	}
	if _, err := ParseStarted([]byte{0, 1}); err == nil {
		t.Fatal("a short answer was read")
	}
	if (AccessPoint{Channel: 1}).MHz() != 2412 || (AccessPoint{Channel: 13}).MHz() != 2472 {
		t.Fatal("channels in MHz")
	}
	if p := params(AddAccessPoint(home.Address)); p[0] != 2 || !bytes.Equal(p[2:8], home.Address[:]) {
		t.Fatalf("% x", p)
	}
	if p := params(home.Stop()); len(p) != 1 || p[0] != 1 {
		t.Fatalf("% x", p)
	}
}

func TestAManagementFrameGoesOutMarkedAndComesInRead(t *testing.T) {
	frame := home.Deauth(phone, ReasonLeaving)
	unit := ManagementUnit(1, frame)
	d := unit[4:]
	if int(le.Uint16(unit)) != len(unit) || unit[2] != dataType || int(le.Uint16(d)) != len(frame) {
		t.Fatalf("lengths: % x", unit[:8])
	}
	if d[22] != 3 || d[23] != 0xff || d[24] != 1 || d[25] != 0xff || le.Uint16(d[26:]) != 0x0088 || !bytes.Equal(d[28:], frame) {
		t.Fatalf("descriptor: % x", d[:28])
	}
	if le.Uint16(ManagementUnit(1, home.ProbeResponse(phone))[4+26:]) != 0x0008 {
		t.Fatal("a probe response is marked robust")
	}
	auth := append(managementHead(SubtypeAuthentication, home.Address, phone, home.Address), 0, 0, 1, 0, 0, 0)
	m, ok := ManagementFrame(handedUp(auth, rxFlagManagement))
	if !ok || m.Subtype != SubtypeAuthentication || m.From != phone || m.Interface != 1 || len(m.Body) != 6 {
		t.Fatalf("%+v %v", m, ok)
	}
	if _, ok := ManagementFrame(handedUp(auth, 0)); ok {
		t.Fatal("a data unit was read as a management frame")
	}
	if _, ok := ManagementFrame(handedUp(auth, rxFlagManagement)[:70]); ok {
		t.Fatal("a cut frame was read")
	}
}

func TestAuthenticationIsAnsweredYesToTheOpenKindOnly(t *testing.T) {
	ask := Management{Subtype: SubtypeAuthentication, From: phone, Body: []byte{0, 0, 1, 0, 0, 0}}
	reply := home.AuthReply(ask)
	if reply[0] != SubtypeAuthentication || !bytes.Equal(reply[4:10], phone[:]) || !bytes.Equal(reply[24:], []byte{0, 0, 2, 0, 0, 0}) {
		t.Fatalf("% x", reply)
	}
	ask.Body = []byte{3, 0, 1, 0, 0, 0} // SAE: WPA3's
	if reply := home.AuthReply(ask); !bytes.Equal(reply[24:], []byte{3, 0, 2, 0, 13, 0}) {
		t.Fatalf("% x", reply[24:])
	}
	ask.Body = []byte{0, 0, 2, 0, 0, 0} // an answer, not a request
	if home.AuthReply(ask) != nil || home.AuthReply(Management{Body: []byte{0, 0}}) != nil {
		t.Fatal("what is no request was answered")
	}
}

func TestAnAssociationRequestIsReadAndAnswered(t *testing.T) {
	body := []byte{0x11, 0x04, 10, 0}
	body = append(body, 0, 3, 'R', 'I', 'O')
	body = append(body, 1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24)
	body = append(body, 50, 6, 0x30, 0x48, 0x60, 0x6c, 0x01, 0x02) // more than twelve in all
	body = append(body, rsnElement...)
	body = append(body, 45, 200, 1, 2) // an element cut short: the walk stops
	m := Management{Subtype: SubtypeAssocRequest, From: phone, Body: body}
	asking, ok := ParseAssociation(m)
	if !ok || asking.SSID != "RIO" || len(asking.Rates) != 12 || !asking.WPA2 || asking.Again {
		t.Fatalf("%+v %v", asking, ok)
	}
	again := Management{Subtype: SubtypeReassocRequest, From: phone, Body: append([]byte{0x11, 0x04, 10, 0, 2, 0, 0, 0, 0, 1}, body[4:]...)}
	if asking, ok := ParseAssociation(again); !ok || !asking.Again || asking.SSID != "RIO" {
		t.Fatalf("%+v %v", asking, ok)
	}
	if _, ok := ParseAssociation(Management{Subtype: SubtypeAssocRequest, Body: []byte{1, 2}}); ok {
		t.Fatal("a cut request was read")
	}
	if _, ok := ParseAssociation(Management{Subtype: SubtypeDeauth, Body: body}); ok {
		t.Fatal("another frame was read as a request")
	}
	open, _ := ParseAssociation(Management{Subtype: SubtypeAssocRequest, Body: body[:9]})
	if open.WPA2 {
		t.Fatal("a station that named no guard was taken to ask for WPA2")
	}
	reply := home.AssocReply(m, StatusSuccess, 2)
	if reply[0] != SubtypeAssocResponse || le.Uint16(reply[26:]) != 0 || le.Uint16(reply[28:]) != 0xc002 || reply[30] != elementRates {
		t.Fatalf("% x", reply[24:])
	}
	if home.AssocReply(again, StatusBadKeyManagement, 0)[0] != SubtypeReassocReply {
		t.Fatal("a reassociation was answered as an association")
	}
}

func TestAStationIsToldToTheFirmwareAndItsAnswersRead(t *testing.T) {
	p := params(StationAdd(1, phone, []byte{0x82, 0x84, 0x0c}, 2))
	if len(p) != 136 || !bytes.Equal(p[:6], phone[:]) || p[6] != 3 || p[7] != 0x82 || le.Uint32(p[120:]) != 0 || le.Uint16(p[124:]) != 2 || p[129] != 1 {
		t.Fatalf("% x ... % x", p[:12], p[120:132])
	}
	if p := params(StationAdd(1, phone, make([]byte, 40), 2)); p[6] != 12 || p[19] != 0 {
		t.Fatal("more rates than the message holds were written")
	}
	if a, err := ParseStationAdded([]byte{4, 0, 1, 0}); err != nil || a.Station != 4 || a.Status != 0 || !a.Asleep {
		t.Fatalf("%+v %v", a, err)
	}
	if _, err := ParseStationAdded([]byte{4}); err == nil {
		t.Fatal("a short answer was read")
	}
}

func TestAStationLostAndWhatIsTakenAway(t *testing.T) {
	lost := append([]byte{4, 1}, phone[:]...)
	if station, address, err := ParseStationLost(lost); err != nil || station != 4 || address != phone {
		t.Fatalf("%d %v %v", station, address, err)
	}
	if _, _, err := ParseStationLost(lost[:5]); err == nil {
		t.Fatal("a short notice was read")
	}
	if p := params(StationDelete(4)); len(p) != 2 || p[0] != 4 {
		t.Fatalf("% x", p)
	}
	if p := params(KeyDelete(7)); len(p) != 1 || p[0] != 7 {
		t.Fatalf("% x", p)
	}
	if p := params(RemoveInterface(1)); len(p) != 1 || p[0] != 1 {
		t.Fatalf("% x", p)
	}
}

func TestAStationsDataFrameIsReadWithItsAddressesTheOtherWayRound(t *testing.T) {
	f := make([]byte, 24)
	f[0], f[1] = 0x08, flagToDS
	copy(f[4:], home.Address[:]) // to the access point
	copy(f[10:], phone[:])       // from the station
	copy(f[16:], home.Address[:])
	f = append(f, 0xaa, 0xaa, 0x03, 0, 0, 0, 0x88, 0x8e, 1, 2, 3)
	in, ok := ClientDataFrame(handedUp(f, 0))
	if !ok || in.From != phone || in.To != home.Address || in.EtherType != EtherTypeEAPOL || !bytes.Equal(in.Payload, []byte{1, 2, 3}) || in.Station != 3 {
		t.Fatalf("%+v %v", in, ok)
	}
	if _, ok := DataFrame(handedUp(f, 0)); ok {
		t.Fatal("a station's frame was read as one from an access point")
	}
}

func TestOnlyProbesForThisNetworkOrForAnyAreAnswered(t *testing.T) {
	probe := func(name string) Management {
		return Management{Subtype: SubtypeProbeRequest, From: phone, Body: append([]byte{0, byte(len(name))}, name...)}
	}
	if !home.ProbeIsFor(probe("RIO")) || !home.ProbeIsFor(probe("")) || !home.ProbeIsFor(Management{Subtype: SubtypeProbeRequest}) {
		t.Fatal("a probe for this network, or for any, was passed over")
	}
	if home.ProbeIsFor(probe("Another")) || home.ProbeIsFor(Management{Subtype: SubtypeBeacon}) {
		t.Fatal("a probe for another network, or another frame, was taken")
	}
	reply := home.ProbeResponse(phone)
	if reply[0] != SubtypeProbeResponse || !bytes.Equal(reply[4:10], phone[:]) || !bytes.HasSuffix(reply, rsnElement) || bytes.Contains(reply[36:], []byte{5, 4, 0, 1, 0, 0}) {
		t.Fatalf("% x", reply)
	}
}

func TestAnOpenNetworkSaysNothingOfAGuard(t *testing.T) {
	open := home
	open.Open = true
	beacon, _ := open.Beacon()
	if le.Uint16(beacon[34:]) != 0x0401 || bytes.Contains(beacon, rsnElement) || bytes.Contains(open.ProbeResponse(phone), rsnElement) {
		t.Fatalf("capability %#x, or an RSN element in an open network's frames", le.Uint16(beacon[34:]))
	}
	p := params(open.Start())
	if le.Uint32(p[44:]) != 0x08 || p[48] != 0x88 || p[49] != 0x8e {
		t.Fatalf("an open network's start: % x", p[44:50])
	}
	if reply := open.AssocReply(Management{Subtype: SubtypeAssocRequest, From: phone}, StatusSuccess, 1); le.Uint16(reply[24:]) != 0x0401 {
		t.Fatalf("capability in the association's answer: %#x", le.Uint16(reply[24:]))
	}
}

func BenchmarkBeacon(b *testing.B) {
	for b.Loop() {
		_, _ = home.Beacon()
	}
}

func BenchmarkParseAssociation(b *testing.B) {
	m := Management{Subtype: SubtypeAssocRequest, Body: append([]byte{0x11, 0x04, 10, 0, 0, 3, 'R', 'I', 'O'}, rsnElement...)}
	for b.Loop() {
		_, _ = ParseAssociation(m)
	}
}
