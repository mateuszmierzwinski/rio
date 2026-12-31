package main

import (
	"errors"
	"fmt"
	"log"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

const (
	joinWithin      = 10 * time.Second
	handshakeWithin = 8 * time.Second
)

// link is a network joined: what frames to and from its access point are marked with.
type link struct {
	net       aicfmac.Network
	station   byte
	qos       bool
	b         aicfmac.Bringup               // the station it was joined as
	confirmed uint32                        // frames sent that asked to be confirmed
	note      func(format string, v ...any) // what happens on the link while it is kept
}

// fiveBonus is how much weaker, in dB, an access point on 5 GHz may be
// heard and still be chosen over one on 2.4 GHz: that band is less crowded
// and carries more, so a little signal is worth giving for it.
const fiveBonus = 10

// choose picks the access point to join among what was heard: of those
// with this name that are guarded by WPA2, the strongest, with 5 GHz
// counted fiveBonus stronger than it is heard. With a band named, only
// access points on it are looked at.
func choose(nets []aicfmac.Network, ssid string, only band) (aicfmac.Network, error) {
	best, found, named := aicfmac.Network{}, false, aicfmac.Network{}
	worth := func(n aicfmac.Network) int {
		if n.Band == aicfmac.Band5G {
			return int(n.RSSI) + fiveBonus
		}
		return int(n.RSSI)
	}
	for _, n := range nets {
		if n.SSID != ssid || !only.has(n) {
			continue
		}
		named = n
		if n.Security == aicfmac.WPA2 && (!found || worth(n) > worth(best)) {
			best, found = n, true
		}
	}
	switch {
	case found:
		return best, nil
	case named.SSID == ssid && ssid != "":
		return named, fmt.Errorf("%w (it is %s)", errNotWPA2, named.Security)
	}
	return aicfmac.Network{}, errNotHeard
}

// forgetTheLastLink drops what is left of a link that ended: the firmware's
// word that it ended (it comes after a leaving this side asked for, too)
// and frames that came on it. Left in place they would end the next link
// as it begins.
func (m *messenger) forgetTheLastLink() {
	for {
		if _, more := m.pull(aicfmac.MsgDisconnected); !more {
			break
		}
	}
	m.frames = nil
}

// associate asks the firmware to join and waits for what became of it.
func associate(m *messenger, b aicfmac.Bringup, n aicfmac.Network) (*link, error) {
	m.forgetTheLastLink()
	status, err := m.Ask(aicfmac.Connect(b.Interface, n, wpa.RSNElement), aicfmac.MsgConnect+1)
	if err != nil {
		return nil, err
	}
	if len(status) > 0 && status[0] != 0 {
		return nil, fmt.Errorf("%w (the firmware's status %d)", errRefused, status[0])
	}
	for deadline := time.Now().Add(joinWithin); ; {
		if r, ok := m.pull(aicfmac.MsgConnected); ok {
			c, err := aicfmac.ParseConnected(r.Params)
			if err != nil {
				return nil, err
			}
			if c.Status != 0 {
				return nil, fmt.Errorf("%w (802.11 status %d)", errRefused, c.Status)
			}
			return &link{net: n, b: b, station: c.Station, qos: c.QoS}, nil
		}
		if err := m.take(time.Until(deadline)); err != nil {
			return nil, fmt.Errorf("%w (waiting to be let in)", err)
		}
	}
}

// send sends one of the key handshake's frames to the access point.
func (l *link) send(m *messenger, b aicfmac.Bringup, eapol []byte) error {
	l.confirmed++
	return m.dev.Write(toData, aicfmac.DataUnit(aicfmac.Outgoing{To: l.net.BSSID, From: b.Address, EtherType: aicfmac.EtherTypeEAPOL,
		Payload: eapol, Interface: b.Interface, Station: l.station, QoS: l.qos, Confirm: l.confirmed}))
}

// install gives the firmware the keys a handshake frame brought, the pair's first.
func (l *link) install(m *messenger, b aicfmac.Bringup, keys *wpa.Keys) error {
	if keys.Pairwise != nil {
		if _, err := m.Ask(aicfmac.PairwiseKey(b.Interface, l.station, *keys.Pairwise), aicfmac.MsgKeyAdd+1); err != nil {
			return err
		}
	}
	_, err := m.Ask(aicfmac.GroupKey(b.Interface, keys.GroupIndex, keys.Group), aicfmac.MsgKeyAdd+1)
	return err
}

// nextEAPOL gives the next key handshake frame the access point sent;
// other frames that came are passed over.
func (m *messenger) nextEAPOL(within time.Duration) ([]byte, error) {
	for deadline := time.Now().Add(within); ; {
		for len(m.frames) > 0 {
			in, ok := aicfmac.DataFrame(m.frames[0])
			m.frames = m.frames[1:]
			if ok && in.EtherType == aicfmac.EtherTypeEAPOL {
				return in.Payload, nil
			}
		}
		if _, gone := m.pull(aicfmac.MsgDisconnected); gone {
			return nil, errDropped
		}
		if err := m.take(time.Until(deadline)); err != nil {
			return nil, err
		}
	}
}

// handshake does the four messages with the access point and installs the
// keys they agree. A frame the handshake refuses is passed over, as one
// sent twice is. A wrong password shows as the access point not going on
// once it was answered (it says nothing, or drops the station), or as the
// third message's code being wrong.
func (l *link) handshake(m *messenger, b aicfmac.Bringup, hs *wpa.Handshake) error {
	answered := false
	for deadline := time.Now().Add(handshakeWithin); !hs.Done(); {
		eapol, err := m.nextEAPOL(time.Until(deadline))
		if answered && (errors.Is(err, errNothingCame) || errors.Is(err, errDropped)) {
			return fmt.Errorf("%w (the access point did not go on after the answer: %s)", errWrongPassword, err.Error())
		}
		if err != nil {
			return fmt.Errorf("the key handshake: %w", err)
		}
		reply, keys, err := hs.Take(eapol)
		if errors.Is(err, wpa.ErrBadMIC) {
			return errWrongPassword
		}
		if err != nil {
			continue
		}
		if err := l.answer(m, b, reply, keys); err != nil {
			return err
		}
		answered = true
	}
	_, err := m.Ask(aicfmac.OpenPort(l.station), aicfmac.MsgControlPort+1)
	return err
}

// answer sends a handshake frame's reply and installs the keys it brought, if any.
func (l *link) answer(m *messenger, b aicfmac.Bringup, reply []byte, keys *wpa.Keys) error {
	if err := l.send(m, b, reply); err != nil {
		return err
	}
	if keys == nil {
		return nil
	}
	if err := l.install(m, b, keys); err != nil {
		return fmt.Errorf("installing the keys: %w", err)
	}
	return nil
}

// join joins the network of this name, among those just heard, with its
// key: choose, be let in, agree the keys.
func join(m *messenger, b aicfmac.Bringup, nets []aicfmac.Network, want wanted, psk [32]byte, random randomSource, logger *log.Logger) (*link, *wpa.Handshake, error) {
	n, err := choose(nets, want.ssid, want.only)
	if err != nil {
		return nil, nil, err
	}
	logger.Printf("joining on channel %d (%d dBm)", aicfmac.ChannelNumber(n.MHz), n.RSSI)
	l, err := associate(m, b, n)
	if err != nil {
		return nil, nil, err
	}
	var snonce wpa.Nonce
	if err := random.Fill(snonce[:]); err != nil {
		return nil, nil, err
	}
	hs := wpa.NewHandshake(psk, wpa.Address(n.BSSID), wpa.Address(b.Address), snonce)
	if err := l.handshake(m, b, hs); err != nil {
		_, _ = m.Ask(aicfmac.Disconnect(b.Interface), aicfmac.MsgDisconnect+1)
		return nil, nil, err
	}
	return l, hs, nil
}

// carry tells the kernel the link is joined: the adapter carries the
// kernel's network from here, as this station, with the computer's set
// address kept or a new one asked for.
func (l *link) carry(m *messenger, b aicfmac.Bringup, keepAddress bool) error {
	flag := func(on bool) byte {
		if on {
			return 1
		}
		return 0
	}
	p := append([]byte{b.Interface, l.station, flag(l.qos)}, b.Address[:]...)
	return m.dev.Write(linkUp, append(p, flag(keepAddress)))
}
