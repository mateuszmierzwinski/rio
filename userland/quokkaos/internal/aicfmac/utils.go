package aicfmac

import (
	"encoding/binary"
	"strings"
)

var le = binary.LittleEndian

// Request is one message to the firmware as the bytes of one USB transfer.
// It goes to the task its id names.
func Request(id uint16, params []byte) []byte {
	out := make([]byte, headBytes+len(params))
	le.PutUint16(out[0:], uint16(len(out)-4)&0x0fff) // #nosec G115 -- a request's parameters are fixed structures: under 4 KiB, and masked to 12 bits
	out[2] = frameType
	le.PutUint16(out[8:], id)
	le.PutUint16(out[10:], id>>10)
	le.PutUint16(out[12:], hostTask)
	le.PutUint16(out[14:], uint16(len(params))) // #nosec G115 -- a request's parameters are fixed structures: under 4 KiB
	copy(out[headBytes:], params)
	return out
}

func words(v ...uint32) []byte {
	out := make([]byte, 4*len(v))
	for i, w := range v {
		le.PutUint32(out[4*i:], w)
	}
	return out
}

// MemoryWrite writes one word of the chip's memory.
func MemoryWrite(addr, value uint32) []byte { return Request(MsgMemoryWrite, words(addr, value)) }

// MaskedWrite writes the bits of mask.
func MaskedWrite(addr, mask, value uint32) []byte {
	return Request(MsgMaskedWrite, words(addr, mask, value))
}

// StackStart tells the firmware the host's stack is there; the answer says whether the chip has 5 GHz.
func StackStart() []byte { return Request(MsgStackStart, []byte{1, 0, 0x20, 0}) }

// FirmwareName asks the firmware what it calls itself.
func FirmwareName() []byte { return Request(MsgFirmwareName, []byte{0}) }

// TxPowerIndex sets the transmit power's steps: for each kind of rate on
// each band, the values the maker ships for this adapter.
func TxPowerIndex() []byte {
	return Request(MsgTxPowerIndex, []byte{1, 9, 10, 10, 9, 8, 10, 9, 9, 8})
}

// RadioCalibrate has the radio calibrate itself on both bands.
func RadioCalibrate() []byte {
	return Request(MsgRadioCalibrate, append(words(0x000000bf, 0x0000003f, 0x0c34c008, 0, 0x00264203), 0, 0, 0, 0))
}

// GetAddress asks for the adapter's own address.
func GetAddress() []byte { return Request(MsgGetAddress, words(1)) }

// Reset puts the firmware's MAC back to its beginning.
func Reset() []byte { return Request(MsgReset, nil) }

// Version asks what the firmware is and can do.
func Version() []byte { return Request(MsgVersion, nil) }

// Configure says what this station can do: 802.11n on 20 and 40 MHz with
// one stream and short guard intervals, 802.11ac and ax as the chip has
// them. Power save is off: a station that sleeps between beacons answers
// late or not at all (30 to 60 of 100 pings went unanswered with it on),
// and this one is not on a battery.
func Configure() []byte {
	p := make([]byte, 112)
	le.PutUint16(p[0:], 0x0963) // HT: LDPC, 20/40 MHz, short GI on both, one stream of RX STBC, long A-MSDUs
	p[2] = 0x1f                 // A-MPDUs of 64 K, 16 us between them
	copy(p[3:], []byte{0xff, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0x96, 0, 1})
	le.PutUint32(p[32:], 0x03987111) // VHT
	le.PutUint16(p[36:], 0xfffe)     // one stream, MCS 0-9, each way
	le.PutUint16(p[38:], 180)
	le.PutUint16(p[40:], 0xfffe)
	le.PutUint16(p[42:], 180)
	copy(p[44:], []byte{0, 0, 2, 0, 0, 0})                                        // HE MAC
	copy(p[50:], []byte{0x06, 0xe0, 0x2b, 0x58, 0x0d, 0xc0, 0xcf, 0, 2, 0x30, 0}) // HE PHY
	le.PutUint16(p[62:], 0xfffd)
	le.PutUint16(p[64:], 0xfffd)
	for at := 66; at < 74; at += 2 {
		le.PutUint16(p[at:], 0xffff)
	}
	copy(p[74:], []byte{0x18, 0x1c, 0x07})
	le.PutUint16(p[100:], 1000)                   // a frame's lifetime, ms
	copy(p[102:], []byte{1, 1, 1, 1, 0, 0, 1, 0}) // 40 MHz at most; n, ac and ax; no power save: this station has mains
	return Request(MsgConfigure, p)
}

// Channels2G4 are the 2.4 GHz channels: 1 to 13, and 14.
func Channels2G4() []Channel {
	var out []Channel
	for mhz := uint16(2412); mhz <= 2472; mhz += 5 {
		out = append(out, Channel{mhz, Band2G4})
	}
	return append(out, Channel{2484, Band2G4})
}

// Channels5G are the 5 GHz channels: 36 to 64, 100 to 144, 149 to 165.
func Channels5G() []Channel {
	var out []Channel
	for _, run := range [][2]uint16{{5180, 5320}, {5500, 5720}, {5745, 5825}} {
		for mhz := run[0]; mhz <= run[1]; mhz += 20 {
			out = append(out, Channel{mhz, Band5G})
		}
	}
	return out
}

const (
	channelBytes  = 6
	channelPower  = 30 // dBm, before any rule lowers it
	channelsMax2G = 14
	channelsMax5G = 28
)

func putChannel(p []byte, c Channel) {
	le.PutUint16(p[0:], c.MHz)
	p[2], p[4] = c.Band, channelPower
}

// ChannelConfig gives the firmware the channels it may use.
func ChannelConfig(with5G bool) []byte {
	p := make([]byte, 254)
	two, five := Channels2G4(), Channels5G()
	if !with5G {
		five = nil
	}
	for i, c := range two {
		putChannel(p[channelBytes*i:], c)
	}
	for i, c := range five {
		putChannel(p[channelBytes*(channelsMax2G+i):], c)
	}
	p[252], p[253] = byte(len(two)), byte(len(five)) // #nosec G115 -- the two bands' channel lists: 14 and 25 entries at most
	return Request(MsgChannels, p)
}

// Start starts the MAC: no radio settings of the host's, the U-APSD
// timeout in ms and the slow clock's accuracy in parts per million.
func Start() []byte {
	p := make([]byte, 72)
	le.PutUint32(p[64:], 300)
	le.PutUint16(p[68:], 20)
	return Request(MsgStart, p)
}

// Coexistence tells the firmware a Bluetooth radio shares the antenna.
func Coexistence() []byte {
	p := make([]byte, 16)
	p[0], p[2] = 1, 1
	return Request(MsgSetCoexistence, p)
}

// AddStation makes the station interface with this address.
func AddStation(a Address) []byte {
	p := make([]byte, 10)
	copy(p[2:], a[:])
	return Request(MsgAddInterface, p)
}

const (
	scanChannelsMax = 42
	scanBytes       = 376
)

// ScanStart asks for an active scan of these channels for any network.
// More channels than a request holds are left out.
func ScanStart(iface byte, channels []Channel) []byte {
	p := make([]byte, scanBytes)
	channels = channels[:min(len(channels), scanChannelsMax)]
	for i, c := range channels {
		putChannel(p[channelBytes*i:], c)
	}
	for i := 352; i < 358; i++ {
		p[i] = 0xff // any access point
	}
	p[366], p[367], p[368] = iface, byte(len(channels)), 1 // #nosec G115 -- a band's channel list: 25 entries at most (and one name, of no length: any)
	return Request(MsgScanStart, p)
}

// 802.11 element ids and the parts of a beacon.
const (
	elementSSID   = 0
	elementRSN    = 48
	elementVendor = 221
	resultHead    = 12 // before the frame in a scan result
	beaconFixed   = 24 + 12
	privacyBit    = 0x0010
	akmPSK        = 2
	akmPSK256     = 6
	akmSAE        = 8
)

// ScanResult reads one scan result: where and how strongly it was heard,
// then the beacon or probe response itself, whose elements say the
// network's name and how it is guarded. A hidden network's name is empty.
func ScanResult(params []byte) (Network, error) {
	if len(params) < resultHead+beaconFixed {
		return Network{}, ErrNotAResult
	}
	frame := params[resultHead:]
	if n := int(le.Uint16(params[0:])); n >= beaconFixed && n <= len(frame) {
		frame = frame[:n]
	}
	net := Network{MHz: le.Uint16(params[4:]), Band: params[6], RSSI: int8(params[9])} // #nosec G115 -- a signed byte on the wire
	copy(net.BSSID[:], frame[16:22])
	privacy := le.Uint16(frame[34:])&privacyBit != 0
	net.SSID, net.Security = readElements(frame[beaconFixed:], privacy)
	return net, nil
}

// readElements walks a beacon's elements for the name and the security.
func readElements(ies []byte, privacy bool) (string, Security) {
	name, sec := "", Open
	if privacy {
		sec = WEP
	}
	for len(ies) >= 2 && int(ies[1]) <= len(ies)-2 {
		body := ies[2 : 2+int(ies[1])]
		switch {
		case ies[0] == elementSSID:
			name = strings.ToValidUTF8(strings.TrimRight(string(body), "\x00"), "?")
		case ies[0] == elementRSN:
			sec = rsnSecurity(body)
		case ies[0] == elementVendor && sec == WEP && len(body) >= 4 && string(body[:4]) == "\x00\x50\xf2\x01":
			sec = WPA
		}
		ies = ies[2+len(body):]
	}
	return name, sec
}

// rsnSecurity reads an RSN element's key managements: after the version,
// the group cipher and the pairwise ciphers come the ways keys are agreed.
func rsnSecurity(rsn []byte) Security {
	if len(rsn) < 8 {
		return WPA2
	}
	at := 8 + 4*int(le.Uint16(rsn[6:]))
	if at+2 > len(rsn) {
		return WPA2
	}
	psk, sae := false, false
	for n := int(le.Uint16(rsn[at:])); n > 0 && at+6 <= len(rsn); n-- {
		switch suite := rsn[at+2 : at+6]; {
		case string(suite[:3]) != "\x00\x0f\xac":
		case suite[3] == akmPSK || suite[3] == akmPSK256:
			psk = true
		case suite[3] == akmSAE:
			sae = true
		}
		at += 4
	}
	switch {
	case psk:
		return WPA2
	case sae:
		return WPA3
	}
	return Enterprise
}

// ChannelNumber is a frequency's channel number, 0 for one that is none.
func ChannelNumber(mhz uint16) int {
	switch {
	case mhz == 2484:
		return 14
	case mhz >= 2412 && mhz <= 2472:
		return int(mhz-2407) / 5
	case mhz >= 5180 && mhz <= 5885:
		return int(mhz-5000) / 5
	}
	return 0
}

// String names a security for a person.
func (s Security) String() string {
	return [...]string{"open", "WEP", "WPA", "WPA2", "WPA3", "enterprise"}[s]
}
