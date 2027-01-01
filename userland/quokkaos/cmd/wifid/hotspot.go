package main

import (
	"encoding/binary"
	"fmt"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

const (
	apUp              byte = 4 // not a transfer: the adapter is an access point from now on
	apStation         byte = 5 // not a transfer: a station joined, or left
	stationsMost           = 8 // what the firmware holds
	groupKeyIndex          = 1
	handshakeAgain         = time.Second // a first message not answered is sent again this often
	handshakeTries         = 4
	wrongKeysMost          = 3 // answers with a wrong password before the station is sent away
	defaultAPChannel       = 6
	stateHotspot           = "hotspot"
	stateHotspotNoKey      = "hotspot-no-key"
)

// client is one station of the access point.
type client struct {
	address   aicfmac.Address
	station   byte   // the firmware's index for it
	aid       uint16 // its number in the network
	shake     *wpa.Authenticator
	asked     time.Time // when the handshake's first message last went
	tries     int
	wrongKeys int
	open      bool // its keys are in place and its port open
}

// hotspot is the adapter as an access point (plan K11.6; Matt, 2026-12-31:
// "device can be WiFi access point", with WPA2): it answers stations that
// join, runs each one's key handshake, and tells the firmware and the
// kernel who is there.
type hotspot struct {
	m         *messenger
	ap        aicfmac.AccessPoint
	psk       [32]byte
	group     wpa.Key
	broadcast byte
	clients   map[aicfmac.Address]*client
	random    randomSource
	note      func(format string, v ...any)
	now       func() time.Time
	confirms  uint32        // numbers the firmware's word that a handshake frame went
	heard     map[byte]bool // the kinds of management frame that came, each written down once
}

// asks sends the requests in turn, each waited for; the first that fails ends it.
func asks(m *messenger, requests ...[]byte) error {
	for _, request := range requests {
		if request == nil {
			return errBeaconTooLong
		}
		if _, err := m.Ask(request, binary.LittleEndian.Uint16(request[8:])+1); err != nil {
			return err
		}
	}
	return nil
}

// begin makes the adapter an access point: its one interface becomes the
// access point's, the beacon is given, the network started, the key for
// frames to everybody made and installed, and the kernel told.
func (h *hotspot) begin(stationInterface byte) error {
	if err := asks(h.m, aicfmac.RemoveInterface(stationInterface)); err != nil {
		return err
	}
	made, err := h.m.Ask(aicfmac.AddAccessPoint(h.ap.Address), aicfmac.MsgAddInterface+1)
	if err != nil || len(made) < 2 || made[0] != 0 {
		return errOr(err, errAPRefused)
	}
	h.ap.Interface = made[1]
	beacon, _ := h.ap.Beacon()
	if err := asks(h.m, aicfmac.SetBeacon(h.ap.Interface, beacon)); err != nil {
		return err
	}
	started, err := h.m.Ask(h.ap.Start(), aicfmac.MsgAPStart+1)
	if err != nil {
		return err
	}
	return h.started(started)
}

// started reads the firmware's word of the start and does what follows it.
func (h *hotspot) started(params []byte) error {
	s, err := aicfmac.ParseStarted(params)
	if err != nil || s.Status != 0 {
		return errOr(err, errAPRefused)
	}
	h.broadcast = s.Broadcast
	if err := h.guard(); err != nil {
		return err
	}
	told := append([]byte{h.ap.Interface, h.broadcast}, h.ap.Address[:]...)
	return h.m.dev.Write(apUp, told)
}

// guard makes and installs the key for frames to everybody; an open network has none.
func (h *hotspot) guard() error {
	if h.ap.Open {
		return nil
	}
	if err := h.random.Fill(h.group[:]); err != nil {
		return err
	}
	return asks(h.m, aicfmac.GroupKey(h.ap.Interface, groupKeyIndex, h.group))
}

// errOr gives the error when there is one, and the other otherwise.
func errOr(err, otherwise error) error {
	if err != nil {
		return err
	}
	return otherwise
}

// end sends every station away, stops the access point and gives the
// adapter its station interface back: its index.
func (h *hotspot) end() (byte, error) {
	for _, c := range h.clients {
		h.remove(c, aicfmac.ReasonLeaving)
	}
	_ = h.m.dev.Write(linkDown, nil)
	if err := asks(h.m, h.ap.Stop(), aicfmac.RemoveInterface(h.ap.Interface)); err != nil {
		return 0, err
	}
	made, err := h.m.Ask(aicfmac.AddStation(h.ap.Address), aicfmac.MsgAddInterface+1)
	if err != nil || len(made) < 2 || made[0] != 0 {
		return 0, errOr(err, errAPRefused)
	}
	return made[1], nil
}

// send puts a management frame on the air.
func (h *hotspot) send(frame []byte) {
	if frame != nil {
		_ = h.m.dev.Write(toData, aicfmac.ManagementUnit(h.ap.Interface, frame))
	}
}

// sendKeyFrame sends a frame of the key handshake to a station.
func (h *hotspot) sendKeyFrame(c *client, eapol []byte) {
	h.confirms++
	_ = h.m.dev.Write(toData, aicfmac.DataUnit(aicfmac.Outgoing{
		To: c.address, From: h.ap.Address, EtherType: aicfmac.EtherTypeEAPOL, Payload: eapol,
		Interface: h.ap.Interface, Station: c.station, Confirm: h.confirms,
	}))
}

// remove forgets a station: told why when a reason is given, taken out of
// the firmware and out of the kernel's table.
func (h *hotspot) remove(c *client, reason uint16) {
	if reason != 0 {
		h.send(h.ap.Deauth(c.address, reason))
	}
	_, _ = h.m.Ask(aicfmac.StationDelete(c.station), aicfmac.MsgStationDelete+1)
	_ = h.m.dev.Write(apStation, append([]byte{0, c.station}, c.address[:]...))
	delete(h.clients, c.address)
}

// freeNumber gives the lowest number no station of the network has.
func (h *hotspot) freeNumber() uint16 {
	for aid := uint16(1); ; aid++ {
		taken := false
		for _, c := range h.clients {
			taken = taken || c.aid == aid
		}
		if !taken {
			return aid
		}
	}
}

// refusalOf says why a station that asks to associate is not let in: 0 when it is.
func (h *hotspot) refusalOf(asking aicfmac.Asking, from aicfmac.Address) uint16 {
	_, here := h.clients[from]
	switch {
	case asking.SSID != h.ap.SSID:
		return aicfmac.StatusRefused
	case !asking.WPA2 && !h.ap.Open:
		return aicfmac.StatusBadKeyManagement
	case len(h.clients) >= stationsMost && !here:
		return aicfmac.StatusTooManyStations
	}
	return aicfmac.StatusSuccess
}

// associate answers a station that asks to join: one let in is told to
// the firmware and the kernel, and its key handshake begins.
func (h *hotspot) associate(m aicfmac.Management) {
	asking, ok := aicfmac.ParseAssociation(m)
	if !ok {
		return
	}
	if status := h.refusalOf(asking, m.From); status != aicfmac.StatusSuccess {
		h.note("station %s asked to join and was refused (status %d)", who(m.From), status)
		h.send(h.ap.AssocReply(m, status, 0))
		return
	}
	if old, here := h.clients[m.From]; here {
		h.remove(old, 0) // it joins anew: its old keys are no use to it
	}
	c := &client{address: m.From, aid: h.freeNumber()}
	added, err := h.m.Ask(aicfmac.StationAdd(h.ap.Interface, c.address, asking.Rates, c.aid), aicfmac.MsgStationAdd+1)
	answer, parseErr := aicfmac.ParseStationAdded(added)
	if err != nil || parseErr != nil || answer.Status != 0 {
		h.send(h.ap.AssocReply(m, aicfmac.StatusTooManyStations, 0))
		return
	}
	c.station = answer.Station
	h.note("station %s associated (number %d): its key handshake begins", who(c.address), c.aid)
	h.clients[c.address] = c
	_ = h.m.dev.Write(apStation, append([]byte{1, c.station}, c.address[:]...))
	h.send(h.ap.AssocReply(m, aicfmac.StatusSuccess, c.aid))
	if h.ap.Open {
		h.welcome(c)
		return
	}
	h.shake(c)
}

// welcome lets a station of an open network send and receive at once: there are no keys to agree.
func (h *hotspot) welcome(c *client) {
	if err := asks(h.m, aicfmac.OpenPort(c.station)); err != nil {
		h.remove(c, aicfmac.ReasonLeaving)
		return
	}
	c.open = true
	h.note("a station joined the open network (%d of %d are here)", len(h.clients), stationsMost)
}

// shake begins a station's key handshake: a fresh random number, and the first message.
func (h *hotspot) shake(c *client) {
	var anonce wpa.Nonce
	if err := h.random.Fill(anonce[:]); err != nil {
		h.remove(c, aicfmac.ReasonHandshakeTimeout)
		return
	}
	c.shake = wpa.NewAuthenticator(h.psk, wpa.Address(h.ap.Address), wpa.Address(c.address), anonce, h.group, groupKeyIndex)
	c.asked, c.tries = h.now(), 1
	h.sendKeyFrame(c, c.shake.First())
}

// who is a station's address for the log: its maker's part, the rest left out.
func who(a aicfmac.Address) string {
	return fmt.Sprintf("%02x:%02x:%02x:..", a[0], a[1], a[2])
}

// hears writes down the first management frame of each kind that comes: whether
// the firmware hands a kind up at all is not known of every kind before it is seen.
func (h *hotspot) hears(subtype byte) {
	if h.heard == nil {
		h.heard = map[byte]bool{}
	}
	if !h.heard[subtype] {
		h.heard[subtype] = true
		h.note("the first management frame of kind %02x came", subtype)
	}
}

// management does what a management frame from a station asks.
func (h *hotspot) management(m aicfmac.Management) {
	h.hears(m.Subtype)
	switch m.Subtype {
	case aicfmac.SubtypeAuthentication:
		h.send(h.ap.AuthReply(m))
	case aicfmac.SubtypeAssocRequest, aicfmac.SubtypeReassocRequest:
		h.associate(m)
	case aicfmac.SubtypeProbeRequest:
		if h.ap.ProbeIsFor(m) {
			h.send(h.ap.ProbeResponse(m.From))
		}
	case aicfmac.SubtypeDeauth, aicfmac.SubtypeDisassociation:
		if c, here := h.clients[m.From]; here {
			h.remove(c, 0)
			h.note("a station left (%d of %d are here)", len(h.clients), stationsMost)
		}
	}
}

// keyFrame takes a frame of the key handshake from a station: answered
// when it asks for an answer, and with the last one the station's keys are
// installed and its port opened.
func (h *hotspot) keyFrame(in aicfmac.Incoming) {
	c, here := h.clients[in.From]
	if !here || c.shake == nil || c.open {
		return
	}
	reply, err := c.shake.Take(in.Payload)
	if err != nil {
		h.wrongKey(c, err)
		return
	}
	if reply != nil {
		h.sendKeyFrame(c, reply)
	}
	if c.shake.Done() {
		h.letIn(c)
	}
}

// wrongKey counts a key frame that was refused; a station that keeps
// proving it has the wrong password is sent away.
func (h *hotspot) wrongKey(c *client, err error) {
	h.note("a key frame from %s was passed over (%v)", who(c.address), err)
	if err != wpa.ErrBadMIC { //nolint:errorlint // a sentinel returned as it is
		return
	}
	if c.wrongKeys++; c.wrongKeys >= wrongKeysMost {
		h.note("a station was sent away: wrong password")
		h.remove(c, aicfmac.ReasonHandshakeTimeout)
	}
}

// letIn installs a station's key and opens its port: its traffic flows.
func (h *hotspot) letIn(c *client) {
	key := c.shake.PairwiseKey()
	if err := asks(h.m, aicfmac.PairwiseKey(h.ap.Interface, c.station, key), aicfmac.OpenPort(c.station)); err != nil {
		h.remove(c, aicfmac.ReasonHandshakeTimeout)
		return
	}
	c.open = true
	h.note("a station joined (%d of %d are here)", len(h.clients), stationsMost)
}

// frames does what each frame that came asks, oldest first.
func (h *hotspot) frames() {
	for _, transfer := range h.m.frames {
		if m, ok := aicfmac.ManagementFrame(transfer); ok {
			h.management(m)
		} else if in, ok := aicfmac.ClientDataFrame(transfer); ok && in.EtherType == aicfmac.EtherTypeEAPOL {
			h.keyFrame(in)
		}
	}
	h.m.frames = h.m.frames[:0]
}

// messages does what the firmware said unasked: a station it lost is forgotten; the rest is let go.
func (h *hotspot) messages() {
	for _, r := range h.m.kept {
		if r.ID != aicfmac.MsgStationLost {
			continue
		}
		if _, address, err := aicfmac.ParseStationLost(r.Params); err == nil {
			if c, here := h.clients[address]; here {
				h.remove(c, 0)
				h.note("a station went out of reach (%d of %d are here)", len(h.clients), stationsMost)
			}
		}
	}
	h.m.kept = h.m.kept[:0]
}

// handshakes sends again the first message of handshakes not answered, and
// sends away a station that never answers.
func (h *hotspot) handshakes() {
	for _, c := range h.clients {
		if c.open || c.shake == nil || h.now().Sub(c.asked) < handshakeAgain {
			continue
		}
		first := c.shake.First()
		if c.tries >= handshakeTries || first == nil {
			h.remove(c, aicfmac.ReasonHandshakeTimeout)
			continue
		}
		c.asked, c.tries = h.now(), c.tries+1
		h.sendKeyFrame(c, first)
	}
}

// joined counts the stations whose keys are in place.
func (h *hotspot) joined() int {
	n := 0
	for _, c := range h.clients {
		if c.open {
			n++
		}
	}
	return n
}
