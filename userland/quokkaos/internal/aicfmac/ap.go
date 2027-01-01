package aicfmac

// The adapter as an access point (plan K11.6): the firmware sends the
// beacon it is given and ciphers the traffic; the host answers stations
// that authenticate and associate, tells the firmware of each one, and
// runs the key handshake. Written from the facts of the maker's driver
// (read, not copied) and from IEEE 802.11.

// Messages of an access point.
const (
	MsgRemoveInterface uint16 = 0x0008
	MsgKeyDelete       uint16 = 0x0026
	MsgSleepChanged    uint16 = 0x0049 // comes by itself: a station sleeps, or woke
	MsgStationLost     uint16 = 0x007d // comes by itself: a station is gone
	MsgStationAdd      uint16 = 0x1407
	MsgStationDelete   uint16 = 0x1409
	MsgAPStart         uint16 = 0x1c00
	MsgAPStop          uint16 = 0x1c02
	MsgSetBeacon       uint16 = 0x1c08
)

const (
	interfaceAP      = 2
	beaconMost       = 512 // what the firmware's message holds of a beacon
	setBeaconBytes   = 516
	apStartBytes     = 52
	stationAddBytes  = 136
	ratesMost        = 12
	timBytes         = 6
	beaconInterval   = 100 // time units between beacons
	txPowerDBm       = 20
	flagManagement   = 0x0008
	flagRobust       = 0x0080
	noStation        = 0xff
	rxFlagManagement = 1 << 1
	macHeader        = 24
	channel1MHz      = 2412
	channelStepMHz   = 5
)

// 802.11 management frames' first bytes, and their fields' numbers.
const (
	SubtypeAssocRequest   byte = 0x00
	SubtypeAssocResponse  byte = 0x10
	SubtypeReassocRequest byte = 0x20
	SubtypeReassocReply   byte = 0x30
	SubtypeProbeRequest   byte = 0x40
	SubtypeProbeResponse  byte = 0x50
	SubtypeBeacon         byte = 0x80
	SubtypeDisassociation byte = 0xa0
	SubtypeAuthentication byte = 0xb0
	SubtypeDeauth         byte = 0xc0

	elementRates    = 1
	elementChannel  = 3
	elementTIM      = 5
	elementERP      = 42
	elementMoreRate = 50

	capabilityESS       = 0x0001
	capabilityPrivacy   = 0x0010
	capabilityShortSlot = 0x0400

	StatusSuccess          uint16 = 0
	StatusRefused          uint16 = 1
	StatusNoSuchAlgorithm  uint16 = 13
	StatusTooManyStations  uint16 = 17
	StatusBadKeyManagement uint16 = 43
	ReasonLeaving          uint16 = 3
	ReasonNotAuthenticated uint16 = 2
	ReasonHandshakeTimeout uint16 = 15
)

// The rates of a 2.4 GHz network, in half megabits; the first four are the ones every station must have.
var (
	firstRates = []byte{0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24}
	moreRates  = []byte{0x30, 0x48, 0x60, 0x6c}
	// The RSN element of a network guarded by WPA2 with a pre-shared key and CCMP.
	rsnElement = []byte{elementRSN, 0x14, 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04, 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04,
		0x01, 0x00, 0x00, 0x0f, 0xac, 0x02, 0x00, 0x00}
)

// AccessPoint is a network this adapter offers.
type AccessPoint struct {
	SSID      string
	Address   Address // the access point's own: the network's id
	Channel   int     // 1 to 13, on 2.4 GHz
	Interface byte
	Open      bool // no password: anybody joins, and a welcome page decides who passes (plan E4.35)
}

// MHz is the middle of the access point's channel.
func (a AccessPoint) MHz() uint16 {
	return uint16(channel1MHz + channelStepMHz*(a.Channel-1)) // #nosec G115 -- a channel of 1 to 13
}

// AddAccessPoint makes the access-point interface with this address.
func AddAccessPoint(a Address) []byte {
	p := make([]byte, 10)
	p[0] = interfaceAP
	copy(p[2:], a[:])
	return Request(MsgAddInterface, p)
}

// RemoveInterface takes an interface away.
func RemoveInterface(iface byte) []byte { return Request(MsgRemoveInterface, []byte{iface}) }

// managementHead is a management frame's first 24 bytes.
func managementHead(subtype byte, to, from, network Address) []byte {
	h := make([]byte, macHeader)
	h[0] = subtype
	copy(h[4:], to[:])
	copy(h[10:], from[:])
	copy(h[16:], network[:])
	return h
}

func element(id byte, body []byte) []byte {
	return append([]byte{id, byte(len(body))}, body...) // #nosec G115 -- an element's body is built here from fixed parts: under 255 bytes
}

// capability is what the network says of itself in two bytes: an access point's, with short slots, and guarded unless it is open.
func (a AccessPoint) capability() []byte {
	c := uint16(capabilityESS | capabilityShortSlot)
	if !a.Open {
		c |= capabilityPrivacy
	}
	return []byte{byte(c), byte(c >> 8)} // #nosec G115 -- a 16-bit value written low byte first
}

// describes is what a beacon and a probe response have in common before
// the traffic map: the fixed fields, the name, the first rates, the channel.
func (a AccessPoint) describes(subtype byte, to Address) []byte {
	f := managementHead(subtype, to, a.Address, a.Address)
	f = append(f, make([]byte, 8)...) // the time: the firmware's to fill
	f = append(f, beaconInterval, 0)
	f = append(f, a.capability()...)
	f = append(f, element(elementSSID, []byte(a.SSID))...)
	f = append(f, element(elementRates, firstRates)...)
	return append(f, element(elementChannel, []byte{byte(a.Channel)})...) // #nosec G115 -- a channel is 1 to 13, checked when the settings are read
}

// follows is what comes after the traffic map: how old stations are
// protected (not at all), the further rates, and how the network is
// guarded; an open network says nothing of a guard.
func (a AccessPoint) follows() []byte {
	f := element(elementERP, []byte{0})
	f = append(f, element(elementMoreRate, moreRates)...)
	if a.Open {
		return f
	}
	return append(f, rsnElement...)
}

// Beacon is the beacon the firmware is to send, whole, and where in it the
// traffic map is: the firmware keeps that part itself.
func (a AccessPoint) Beacon() (frame []byte, mapAt int) {
	broadcast := Address{0xff, 0xff, 0xff, 0xff, 0xff, 0xff}
	frame = a.describes(SubtypeBeacon, broadcast)
	mapAt = len(frame)
	frame = append(frame, elementTIM, 4, 0, 1, 0, 0) // every beacon is a delivery beacon
	return append(frame, a.follows()...), mapAt
}

// ProbeResponse answers a station that asked who is there.
func (a AccessPoint) ProbeResponse(to Address) []byte {
	return append(a.describes(SubtypeProbeResponse, to), a.follows()...)
}

// SetBeacon gives the firmware the beacon. One longer than the message holds is not sent: nil.
func SetBeacon(iface byte, beacon []byte) []byte {
	if len(beacon) > beaconMost {
		return nil
	}
	p := make([]byte, setBeaconBytes)
	p[0] = iface
	le.PutUint16(p[2:], uint16(len(beacon))) // #nosec G115 -- at most beaconMost
	copy(p[4:], beacon)
	return Request(MsgSetBeacon, p)
}

// basicRates picks the rates every station must have out of a beacon's rates: the ones marked so.
func basicRates(rates []byte) []byte {
	var basic []byte
	for _, r := range rates {
		if r&0x80 != 0 && r&0x7f <= 108 && len(basic) < ratesMost {
			basic = append(basic, r)
		}
	}
	return basic
}

// Start makes the firmware an access point on its channel: it sends the
// beacon given before, and the key handshake's frames stay the host's.
func (a AccessPoint) Start() []byte {
	beacon, mapAt := a.Beacon()
	p := make([]byte, apStartBytes)
	basic := basicRates(append(append([]byte{}, firstRates...), moreRates...))
	p[0] = byte(copy(p[1:13], basic)) // #nosec G115 -- copy gives at most the twelve bytes of room
	le.PutUint16(p[14:], a.MHz())
	p[16], p[18] = Band2G4, txPowerDBm
	le.PutUint32(p[20:], uint32(a.MHz()))
	le.PutUint16(p[36:], uint16(len(beacon))) // #nosec G115 -- a beacon is a few hundred bytes
	le.PutUint16(p[38:], uint16(mapAt))       // #nosec G115 -- within the beacon
	le.PutUint16(p[40:], beaconInterval)
	flags := uint32(flagWPAInUse) // the maker's driver sets this for every network that is not WEP, an open one too
	if !a.Open {
		flags |= flagHostPort
	}
	le.PutUint32(p[44:], flags)
	p[48], p[49] = byte(EtherTypeEAPOL>>8), byte(EtherTypeEAPOL&0xff)
	p[50], p[51] = timBytes, a.Interface
	return Request(MsgAPStart, p)
}

// Started is what the firmware says of an access point it started.
type Started struct {
	Status       byte // 0: it sends beacons
	ChannelIndex byte
	Broadcast    byte // the station index frames to everybody are sent to
}

// ParseStarted reads the firmware's word of an access point's start.
func ParseStarted(params []byte) (Started, error) {
	if len(params) < 4 {
		return Started{}, ErrShortAnswer
	}
	return Started{Status: params[0], ChannelIndex: params[2], Broadcast: params[3]}, nil
}

// Stop ends the access point.
func (a AccessPoint) Stop() []byte { return Request(MsgAPStop, []byte{a.Interface}) }

// ManagementUnit is a management frame as the transfer the firmware takes:
// a data unit marked as a management frame, sent as it is.
func ManagementUnit(iface byte, frame []byte) []byte {
	out := make([]byte, 4+descriptorBytes+len(frame))
	d := out[4:]
	le.PutUint16(d[0:], uint16(len(frame))) // #nosec G115 -- a management frame is short
	d[22], d[23], d[24], d[25] = queueVoice, 0xff, iface, noStation
	flags := uint16(flagManagement)
	if frame[0] == SubtypeDeauth || frame[0] == SubtypeDisassociation {
		flags |= flagRobust
	}
	le.PutUint16(d[26:], flags)
	copy(d[descriptorBytes:], frame)
	le.PutUint16(out[0:], uint16(len(out))&0x0fff) // #nosec G115 -- masked
	out[2] = dataType
	return out
}

// Management is a management frame the firmware received.
type Management struct {
	Subtype   byte
	From      Address
	Body      []byte // after the 24-byte head
	Interface byte
}

// ManagementFrame reads a received management frame; ok is false for any other transfer.
func ManagementFrame(transfer []byte) (m Management, ok bool) {
	if len(transfer) < rxHead+macHeader || !IsData(transfer) || transfer[48]&rxFlagManagement == 0 {
		return m, false
	}
	f := transfer[rxHead:]
	if n := int(le.Uint16(transfer)); n >= macHeader && n <= len(f) {
		f = f[:n]
	}
	if f[0]&frameTypeMask != 0 {
		return m, false
	}
	m.Subtype, m.Body, m.Interface = f[0]&0xf0, f[macHeader:], transfer[49]
	copy(m.From[:], f[10:16])
	return m, true
}
