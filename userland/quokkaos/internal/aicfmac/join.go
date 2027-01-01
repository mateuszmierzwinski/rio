package aicfmac

// Messages of joining a network and of the keys.
const (
	MsgKeyAdd       uint16 = 0x0024
	MsgControlPort  uint16 = 0x1404
	MsgConnect      uint16 = 0x1800
	MsgConnected    uint16 = 0x1802 // comes by itself: what became of a connect
	MsgDisconnect   uint16 = 0x1803
	MsgDisconnected uint16 = 0x1805 // comes by itself: the link is down
)

const (
	connectBytes     = 320
	connectElements  = 256
	flagHostPort     = 1 << 0 // the key handshake's frames are the host's to send and take
	flagWPAInUse     = 1 << 3
	cipherCCMP       = 2
	groupKeyStation  = 0xff
	reasonLeaving    = 3 // the station is leaving
	dataType         = 0x01
	descriptorBytes  = 28
	wantConfirmation = 0x80000000
	queueBestEffort  = 1
	queueVoice       = 3
	rxHead           = 60 // before the 802.11 frame in a received data unit
	rxFlagUpload     = 1 << 6
)

// EtherTypeEAPOL is the key handshake's frames' type.
const EtherTypeEAPOL uint16 = 0x888e

// Connect asks the firmware to join a network guarded by WPA2: its name,
// its access point and channel, and the elements the station says of
// itself (the RSN element). The key handshake's frames stay the host's.
func Connect(iface byte, n Network, elements []byte) []byte {
	p := make([]byte, connectBytes)
	p[0] = byte(copy(p[1:33], n.SSID)) // #nosec G115 -- copy gives at most the 32 bytes of room
	copy(p[34:], n.BSSID[:])
	le.PutUint16(p[40:], n.MHz)
	p[42] = n.Band
	le.PutUint32(p[48:], flagHostPort|flagWPAInUse)
	p[52], p[53] = byte(EtherTypeEAPOL>>8), byte(EtherTypeEAPOL&0xff)
	le.PutUint16(p[54:], uint16(copy(p[64:64+connectElements], elements))) // #nosec G115 -- copy gives at most connectElements
	p[60] = 1                                                              // U-APSD for voice alone
	p[61] = iface
	return Request(MsgConnect, p)
}

// Connected is what became of a connect.
type Connected struct {
	Status       uint16 // 802.11's status code: 0 is joined
	BSSID        Address
	Station      byte // the access point's index: for frames, keys and the port
	ChannelIndex byte
	QoS          bool
}

// ParseConnected reads the firmware's word of a connect's outcome.
func ParseConnected(params []byte) (Connected, error) {
	if len(params) < 13 {
		return Connected{}, ErrShortAnswer
	}
	c := Connected{Status: le.Uint16(params), Station: params[10], ChannelIndex: params[11], QoS: params[12] != 0}
	copy(c.BSSID[:], params[2:8])
	return c, nil
}

func keyAdd(iface, station, index byte, key [16]byte, pairwise byte) []byte {
	p := make([]byte, 44)
	p[0], p[1], p[4] = index, station, byte(len(key))
	copy(p[8:], key[:])
	p[40], p[41], p[43] = cipherCCMP, iface, pairwise
	return Request(MsgKeyAdd, p)
}

// PairwiseKey installs the key traffic with the access point is ciphered with.
func PairwiseKey(iface, station byte, key [16]byte) []byte {
	return keyAdd(iface, station, 0, key, 1)
}

// GroupKey installs the key the access point's broadcasts are ciphered with.
func GroupKey(iface, index byte, key [16]byte) []byte {
	return keyAdd(iface, groupKeyStation, index, key, 0)
}

// OpenPort lets every frame pass to and from the access point, the keys being in place.
func OpenPort(station byte) []byte { return Request(MsgControlPort, []byte{station, 1}) }

// Disconnect leaves the network.
func Disconnect(iface byte) []byte {
	return Request(MsgDisconnect, []byte{reasonLeaving, 0, iface, 0})
}

// Outgoing is one frame for the firmware to send: an Ethernet frame's
// addresses and type, and what follows them.
type Outgoing struct {
	To, From  Address
	EtherType uint16
	Payload   []byte
	Interface byte
	Station   byte
	QoS       bool
	Confirm   uint32 // not 0: the firmware says when it was sent, naming this number less one
}

// DataUnit is a frame as the transfer the firmware takes: a head, a
// description of the frame, and its payload. One whose sending is to be
// confirmed is padded to whole words.
func DataUnit(o Outgoing) []byte {
	out := make([]byte, 4+descriptorBytes+len(o.Payload))
	d := out[4:]
	le.PutUint16(d[0:], uint16(len(o.Payload))) // #nosec G115 -- a frame is an Ethernet payload: at most 1,500 bytes
	copy(d[8:], o.To[:])
	copy(d[14:], o.From[:])
	d[20], d[21] = byte(o.EtherType>>8), byte(o.EtherType&0xff)
	d[22], d[23] = queueBestEffort, 0xff
	if o.QoS {
		d[23] = 0
	}
	d[24], d[25] = o.Interface, o.Station
	copy(d[descriptorBytes:], o.Payload)
	if o.Confirm != 0 {
		le.PutUint32(d[4:], wantConfirmation|(o.Confirm-1))
		d[22] = queueVoice
		if o.QoS {
			d[23] = 7
		}
		for len(out)%4 != 0 {
			out = append(out, 0)
		}
	}
	le.PutUint16(out[0:], uint16(len(out))&0x0fff) // #nosec G115 -- a frame and its description: under 4 KiB, and masked to 12 bits
	out[2] = dataType
	return out
}

// Incoming is one data frame the firmware received, as an Ethernet frame's parts.
type Incoming struct {
	To, From  Address
	EtherType uint16
	Payload   []byte
	Station   byte
}

// 802.11 data frame bits.
const (
	frameTypeMask   = 0x0c
	frameTypeData   = 0x08
	subtypeQoS      = 0x80
	subtypeNoData   = 0x40
	flagToDS        = 0x01
	flagFromDS      = 0x02
	flagOrder       = 0x80
	flagProtected   = 0x40
	qosAMSDU        = 0x80
	ccmpHeaderBytes = 8
	snapBytes       = 8
)

// IsData says whether a transfer from the firmware is a data frame and no message.
func IsData(transfer []byte) bool {
	return len(transfer) >= 4 && transfer[2]&0x10 == 0
}

// bodyAt says where a plain data frame's payload begins: past its head,
// what QoS adds, the cipher's head and the LLC/SNAP head that must be
// there. ok is false for several frames in one and for a frame cut short.
func bodyAt(f []byte) (at int, ok bool) {
	at = 24
	if f[0]&subtypeQoS != 0 {
		if len(f) < 26 || f[24]&qosAMSDU != 0 {
			return 0, false
		}
		at += 2
		if f[1]&flagOrder != 0 {
			at += 4
		}
	}
	if f[1]&flagProtected != 0 {
		at += ccmpHeaderBytes
	}
	if len(f) < at+snapBytes || string(f[at:at+6]) != "\xaa\xaa\x03\x00\x00\x00" {
		return 0, false
	}
	return at, true
}

// DataFrame reads a received data unit: the firmware's head, then the
// 802.11 frame, already deciphered but with its cipher's head left in. ok is
// false for a frame that is not for the host, is no plain data frame from
// the access point (several frames in one are the kernel's to split), or is
// cut short.
func DataFrame(transfer []byte) (in Incoming, ok bool) {
	return dataFrame(transfer, flagFromDS)
}

// dataFrame reads a received data unit going the way `way` says (from the
// network to a station, or from a station to the network): the addresses
// stand in different places for the two.
func dataFrame(transfer []byte, way byte) (in Incoming, ok bool) {
	if len(transfer) < rxHead+24 || !IsData(transfer) || transfer[48]&rxFlagUpload == 0 {
		return in, false
	}
	f := transfer[rxHead:]
	if n := int(le.Uint16(transfer)); n >= 24 && n <= len(f) {
		f = f[:n]
	}
	if f[0]&frameTypeMask != frameTypeData || f[0]&subtypeNoData != 0 || f[1]&(flagToDS|flagFromDS) != way {
		return in, false
	}
	at, ok := bodyAt(f)
	if !ok {
		return in, false
	}
	copy(in.To[:], f[4:10])
	copy(in.From[:], f[16:22])
	if way == flagToDS {
		copy(in.To[:], f[16:22])
		copy(in.From[:], f[10:16])
	}
	in.EtherType = uint16(f[at+6])<<8 | uint16(f[at+7])
	in.Payload, in.Station = f[at+snapBytes:], transfer[50]
	return in, true
}
