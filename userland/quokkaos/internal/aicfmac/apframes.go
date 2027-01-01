package aicfmac

// The frames by which a station joins an access point, read and answered.

const (
	authBytes         = 6
	assocFixed        = 4  // capability and listen interval
	reassocFixed      = 10 // and the access point the station comes from
	aidMarks          = 0xc000
	algorithmOpen     = 0
	authFromStation   = 1
	authFromAP        = 2
	stationFlagsPlain = 0 // no QoS, no HT: the rates of the beacon alone
)

// AuthReply answers a station's authentication frame: yes to the open
// kind, which is all WPA2 with a pre-shared key uses; nil for a frame that
// is no request (too short, or not the first of its exchange).
func (a AccessPoint) AuthReply(m Management) []byte {
	if len(m.Body) < authBytes || le.Uint16(m.Body[2:]) != authFromStation {
		return nil
	}
	status := StatusSuccess
	if le.Uint16(m.Body) != algorithmOpen {
		status = StatusNoSuchAlgorithm
	}
	f := managementHead(SubtypeAuthentication, m.From, a.Address, a.Address)
	f = le.AppendUint16(f, le.Uint16(m.Body)) // the algorithm asked for
	f = le.AppendUint16(f, authFromAP)
	return le.AppendUint16(f, status)
}

// Asking is what a station says when it asks to associate.
type Asking struct {
	SSID  string
	Rates []byte // the rates it has, at most twelve
	WPA2  bool   // it asks for CCMP with a pre-shared key
	Again bool   // it says it was with an access point of this network before
}

// elementsOf walks a frame's elements and hands each to take; it stops at one that is cut short.
func elementsOf(body []byte, take func(id byte, value []byte)) {
	for len(body) >= 2 && int(body[1]) <= len(body)-2 {
		take(body[0], body[2:2+int(body[1])])
		body = body[2+int(body[1]):]
	}
}

// ParseAssociation reads an association or reassociation request's body.
func ParseAssociation(m Management) (Asking, bool) {
	fixed := assocFixed
	if m.Subtype == SubtypeReassocRequest {
		fixed = reassocFixed
	}
	if len(m.Body) < fixed || (m.Subtype != SubtypeAssocRequest && m.Subtype != SubtypeReassocRequest) {
		return Asking{}, false
	}
	asking := Asking{Again: m.Subtype == SubtypeReassocRequest}
	elementsOf(m.Body[fixed:], func(id byte, value []byte) {
		switch id {
		case elementSSID:
			asking.SSID = string(value)
		case elementRates, elementMoreRate:
			asking.Rates = append(asking.Rates, value[:min(len(value), ratesMost-len(asking.Rates))]...)
		case elementRSN:
			asking.WPA2 = rsnSecurity(value) == WPA2
		}
	})
	return asking, true
}

// ProbeIsFor says whether a probe request asks for this network: it names
// it, or names none (it asks who is there at all).
func (a AccessPoint) ProbeIsFor(m Management) bool {
	asked, named := "", false
	elementsOf(m.Body, func(id byte, value []byte) {
		if id == elementSSID && !named {
			asked, named = string(value), true
		}
	})
	return m.Subtype == SubtypeProbeRequest && (asked == "" || asked == a.SSID)
}

// AssocReply answers a station that asked to associate: the status, and
// with success the number the station has in this network.
func (a AccessPoint) AssocReply(m Management, status, aid uint16) []byte {
	subtype := SubtypeAssocResponse
	if m.Subtype == SubtypeReassocRequest {
		subtype = SubtypeReassocReply
	}
	f := managementHead(subtype, m.From, a.Address, a.Address)
	f = append(f, a.capability()...)
	f = le.AppendUint16(f, status)
	f = le.AppendUint16(f, aid|aidMarks)
	f = append(f, element(elementRates, firstRates)...)
	return append(f, element(elementMoreRate, moreRates)...)
}

// Deauth tells a station it is no longer of this network, and why.
func (a AccessPoint) Deauth(to Address, reason uint16) []byte {
	return le.AppendUint16(managementHead(SubtypeDeauth, to, a.Address, a.Address), reason)
}

// StationAdd tells the firmware of a station that associated: its address,
// its rates and its number. It is added as a plain station: no QoS, no HT.
func StationAdd(iface byte, station Address, rates []byte, aid uint16) []byte {
	p := make([]byte, stationAddBytes)
	copy(p[0:], station[:])
	p[6] = byte(copy(p[7:7+ratesMost], rates)) // #nosec G115 -- copy gives at most ratesMost
	le.PutUint32(p[120:], stationFlagsPlain)
	le.PutUint16(p[124:], aid)
	p[129] = iface
	return Request(MsgStationAdd, p)
}

// StationAdded is the firmware's answer to a station added.
type StationAdded struct {
	Station byte // its index: for frames, keys and the port
	Status  byte // 0: added
	Asleep  bool
}

// ParseStationAdded reads the firmware's answer to a station added.
func ParseStationAdded(params []byte) (StationAdded, error) {
	if len(params) < 3 {
		return StationAdded{}, ErrShortAnswer
	}
	return StationAdded{Station: params[0], Status: params[1], Asleep: params[2] != 0}, nil
}

// StationDelete tells the firmware a station is gone.
func StationDelete(station byte) []byte { return Request(MsgStationDelete, []byte{station, 0}) }

// ParseStationLost reads the firmware's word that a station is gone: its index and address.
func ParseStationLost(params []byte) (station byte, address Address, err error) {
	if len(params) < 8 {
		return 0, address, ErrShortAnswer
	}
	copy(address[:], params[2:8])
	return params[0], address, nil
}

// KeyDelete takes a key out of the firmware by the number it gave when the key was added.
func KeyDelete(hardwareKey byte) []byte { return Request(MsgKeyDelete, []byte{hardwareKey}) }

// ClientDataFrame reads a data frame a station of this access point sent:
// as DataFrame, for frames going to the network and not coming from it.
func ClientDataFrame(transfer []byte) (Incoming, bool) {
	return dataFrame(transfer, flagToDS)
}
