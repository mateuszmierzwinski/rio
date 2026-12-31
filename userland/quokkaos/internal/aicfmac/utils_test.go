package aicfmac

import (
	"errors"
	"testing"
)

func TestRequestGoesToTheTaskItsIdNames(t *testing.T) {
	r := Request(MsgScanStart, []byte{1, 2})
	if len(r) != 18 || r[0] != 14 || r[2] != 0x11 || le.Uint16(r[8:]) != 0x1000 || le.Uint16(r[10:]) != 4 || le.Uint16(r[12:]) != 100 || le.Uint16(r[14:]) != 2 {
		t.Fatalf("% x", r)
	}
	if d := le.Uint16(MemoryWrite(1, 2)[10:]); d != 1 {
		t.Fatalf("a memory write goes to task %d", d)
	}
	if d := le.Uint16(Reset()[10:]); d != 0 || len(Reset()) != 16 {
		t.Fatalf("reset: task %d, %d bytes", d, len(Reset()))
	}
}

func TestParameterSizes(t *testing.T) {
	for name, c := range map[string]struct {
		request []byte
		params  int
	}{
		"stack start": {StackStart(), 4}, "firmware name": {FirmwareName(), 1}, "tx power": {TxPowerIndex(), 10},
		"calibrate": {RadioCalibrate(), 24}, "address": {GetAddress(), 4}, "configure": {Configure(), 112},
		"channels": {ChannelConfig(true), 254}, "start": {Start(), 72}, "coexistence": {Coexistence(), 16},
		"add station": {AddStation(Address{1}), 10}, "scan": {ScanStart(0, Channels2G4()), 376}, "masked": {MaskedWrite(1, 2, 3), 12},
	} {
		if got := int(le.Uint16(c.request[14:])); got != c.params || len(c.request) != 16+c.params {
			t.Errorf("%s: %d bytes of parameters, want %d", name, got, c.params)
		}
	}
}

func TestConfigureSaysWhatTheStationCanDo(t *testing.T) {
	p := Configure()[16:]
	if le.Uint16(p[0:]) != 0x0963 || p[2] != 0x1f || p[3] != 0xff || p[13] != 0x96 || le.Uint32(p[32:]) != 0x03987111 {
		t.Fatalf("HT and VHT: % x", p[:36])
	}
	if le.Uint16(p[100:]) != 1000 || p[102] != 1 || p[105] != 1 || p[106] != 0 || p[107] != 0 || p[108] != 1 || p[109] != 0 {
		t.Fatalf("the tail: % x", p[100:])
	}
}

func TestChannels(t *testing.T) {
	two, five := Channels2G4(), Channels5G()
	if len(two) != 14 || two[0].MHz != 2412 || two[12].MHz != 2472 || two[13].MHz != 2484 {
		t.Fatalf("2.4 GHz: %v", two)
	}
	if len(five) != 25 || five[0].MHz != 5180 || five[8].MHz != 5500 || five[24].MHz != 5825 || five[0].Band != Band5G {
		t.Fatalf("5 GHz: %v", five)
	}
	p := ChannelConfig(true)[16:]
	if le.Uint16(p[0:]) != 2412 || p[4] != 30 || le.Uint16(p[84:]) != 5180 || p[86] != 1 || p[252] != 14 || p[253] != 25 {
		t.Fatalf("both bands: first % x, 5 GHz % x, counts %d %d", p[:6], p[84:90], p[252], p[253])
	}
	if p := ChannelConfig(false)[16:]; p[253] != 0 || le.Uint16(p[84:]) != 0 {
		t.Fatalf("2.4 GHz alone has 5 GHz channels")
	}
	for mhz, want := range map[uint16]int{2412: 1, 2437: 6, 2472: 13, 2484: 14, 5180: 36, 5500: 100, 5825: 165, 900: 0} {
		if got := ChannelNumber(mhz); got != want {
			t.Errorf("%d MHz is channel %d, want %d", mhz, got, want)
		}
	}
}

func TestScanStart(t *testing.T) {
	many := make([]Channel, 50)
	p := ScanStart(3, many)[16:]
	if p[366] != 3 || p[367] != 42 || p[368] != 1 || p[352] != 0xff || p[357] != 0xff || p[252] != 0 {
		t.Fatalf("iface %d, channels %d, names %d", p[366], p[367], p[368])
	}
	if p := AddStation(Address{1, 2, 3, 4, 5, 6})[16:]; p[0] != 0 || p[2] != 1 || p[7] != 6 {
		t.Fatalf("add station % x", p)
	}
}

// result is a scan result as the firmware gives one.
func result(rssi int8, mhz uint16, capability uint16, bssid Address, ies ...byte) []byte {
	frame := make([]byte, beaconFixed)
	copy(frame[16:], bssid[:])
	le.PutUint16(frame[34:], capability)
	frame = append(frame, ies...)
	p := make([]byte, resultHead)
	le.PutUint16(p[0:], uint16(len(frame)))
	le.PutUint16(p[4:], mhz)
	p[9] = byte(rssi)
	if mhz > 5000 {
		p[6] = Band5G
	}
	return append(p, frame...)
}

func ie(id byte, body ...byte) []byte { return append([]byte{id, byte(len(body))}, body...) }

func rsn(akms ...byte) []byte {
	body := []byte{1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, byte(len(akms)), 0}
	for _, a := range akms {
		body = append(body, 0, 0x0f, 0xac, a)
	}
	return ie(elementRSN, body...)
}

func TestScanResult(t *testing.T) {
	bssid := Address{0xaa, 0xbb, 0xcc, 1, 2, 3}
	n, err := ScanResult(result(-57, 5180, privacyBit, bssid, append(ie(elementSSID, []byte("Home net")...), rsn(akmPSK)...)...))
	if err != nil || n.SSID != "Home net" || n.BSSID != bssid || n.MHz != 5180 || n.Band != Band5G || n.RSSI != -57 || n.Security != WPA2 {
		t.Fatalf("%+v %v", n, err)
	}
	for name, c := range map[string]struct {
		capability uint16
		ies        []byte
		want       Security
	}{
		"open":                {0, ie(elementSSID, 'a'), Open},
		"WEP":                 {privacyBit, ie(elementSSID, 'a'), WEP},
		"WPA":                 {privacyBit, ie(elementVendor, 0, 0x50, 0xf2, 1, 1, 0), WPA},
		"WPA3":                {privacyBit, rsn(akmSAE), WPA3},
		"WPA2 and WPA3":       {privacyBit, rsn(akmSAE, akmPSK), WPA2},
		"enterprise":          {privacyBit, rsn(1), Enterprise},
		"a short RSN element": {privacyBit, ie(elementRSN, 1, 0), WPA2},
		"another's vendor":    {privacyBit, ie(elementVendor, 0, 0x50, 0xf2, 2, 1, 0), WEP},
	} {
		if n, err := ScanResult(result(-40, 2412, c.capability, bssid, c.ies...)); err != nil || n.Security != c.want {
			t.Errorf("%s: %v %v", name, n.Security, err)
		}
	}
}

func TestScanResultRefusesWhatIsNoBeacon(t *testing.T) {
	if _, err := ScanResult(make([]byte, 20)); !errors.Is(err, ErrNotAResult) {
		t.Fatalf("a scrap: %v", err)
	}
	cut := result(-40, 2412, 0, Address{}, 0, 30, 'x') // an element that says more than is there
	if n, err := ScanResult(cut); err != nil || n.SSID != "" {
		t.Fatalf("a cut element: %+v %v", n, err)
	}
	hidden := result(-40, 2412, 0, Address{}, ie(elementSSID, 0, 0, 0)...)
	if n, _ := ScanResult(hidden); n.SSID != "" {
		t.Fatalf("a hidden network is named %q", n.SSID)
	}
	odd := result(-40, 2412, 0, Address{}, ie(elementSSID, 0xff, 'a')...)
	if n, _ := ScanResult(odd); n.SSID != "?a" {
		t.Fatalf("a name that is no text: %q", n.SSID)
	}
	if WPA2.String() != "WPA2" || Open.String() != "open" {
		t.Fatal("names")
	}
}

func BenchmarkRequest(b *testing.B) {
	p := make([]byte, 112)
	for b.Loop() {
		Request(MsgConfigure, p)
	}
}

func BenchmarkConfigure(b *testing.B) {
	for b.Loop() {
		Configure()
	}
}

func BenchmarkChannelConfig(b *testing.B) {
	for b.Loop() {
		ChannelConfig(true)
	}
}

func BenchmarkScanStart(b *testing.B) {
	c := append(Channels2G4(), Channels5G()...)
	for b.Loop() {
		ScanStart(0, c)
	}
}

func BenchmarkScanResult(b *testing.B) {
	r := result(-57, 5180, privacyBit, Address{1}, append(ie(elementSSID, []byte("Home net")...), rsn(akmPSK)...)...)
	for b.Loop() {
		_, _ = ScanResult(r)
	}
}

func BenchmarkChannelNumber(b *testing.B) {
	for b.Loop() {
		ChannelNumber(5500)
	}
}

func BenchmarkSmallRequests(b *testing.B) {
	for b.Loop() {
		MemoryWrite(1, 2)
		MaskedWrite(1, 2, 3)
		StackStart()
		FirmwareName()
		TxPowerIndex()
		RadioCalibrate()
		GetAddress()
		Reset()
		Version()
		Start()
		Coexistence()
		AddStation(Address{})
		Channels2G4()
		Channels5G()
	}
}
