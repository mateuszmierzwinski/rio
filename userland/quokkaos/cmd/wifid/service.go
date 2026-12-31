package main

import (
	"context"
	"errors"
	"log"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

const retryAfter = 5 * time.Second

// service keeps the system's network on one Wi-Fi network: joined, and
// joined again whenever the link is lost, until it is told to stop or its
// time is up.
type service struct {
	dev         device
	files       aicboot.FileReader
	keys        keyStore
	random      randomSource
	sleep       aicboot.Sleeper
	logger      *log.Logger
	ssid        string
	only        band
	hold        time.Duration // 0: until stopped
	keepAddress bool
	ready       bool // the adapter's firmware is known to run: it is not started again for a link that was only lost
}

// serve joins and holds the link, again and again. It ends when the
// context does or the time is up (nil), or when the network's key is
// missing or wrong: trying again would not mend those.
func (s *service) serve(ctx context.Context) error {
	psk, err := s.keys.Load(s.ssid)
	if err != nil {
		return err
	}
	for began := time.Now(); ctx.Err() == nil && (s.hold == 0 || time.Since(began) < s.hold); {
		left := time.Duration(0)
		if s.hold != 0 {
			left = s.hold - time.Since(began)
		}
		err := s.once(ctx, psk, left)
		if errors.Is(err, errWrongPassword) {
			return err
		}
		if err != nil && ctx.Err() == nil {
			s.logger.Printf("the link is down (%v); joining again in %v", err, retryAfter)
			s.sleep.Sleep(retryAfter)
		}
	}
	return nil
}

// once readies the adapter, joins, gives the link to the kernel and keeps
// it until it is lost, the context ends or `left` has passed (0: no limit).
func (s *service) once(ctx context.Context, psk [32]byte, left time.Duration) error {
	if !s.ready {
		if err := startFirmware(s.dev, s.files, s.logger); err != nil {
			return err
		}
		s.ready = true
	}
	m, b, err := bringUp(s.dev, s.files, s.logger)
	if err != nil {
		s.ready = !errors.Is(err, errNoAdapter) && !errors.Is(err, errNothingCame) // silent or gone: begun again from its firmware
		return err
	}
	m.say = func(text string) { s.logger.Printf("firmware: %s", text) }
	l, hs, err := join(m, b, wanted{ssid: s.ssid, only: s.only}, psk, s.random, s.logger)
	if err != nil {
		return err
	}
	l.note = s.logger.Printf
	if err := l.carry(m, b, s.keepAddress); err != nil {
		return err
	}
	s.logger.Printf("joined on channel %d: the system's network is carried by Wi-Fi", aicfmac.ChannelNumber(l.net.MHz))
	err = l.keep(ctx, m, b, hs, left)
	s.ready = !errors.Is(err, errNoAdapter)
	_ = s.dev.Write(linkDown, nil)
	_, _ = m.Ask(aicfmac.Disconnect(b.Interface), aicfmac.MsgDisconnect+1)
	return err
}

// keep serves the link until the context ends or the time is up (nil), or
// the access point drops the station (an error): a renewed group key is
// taken and installed meanwhile.
func (l *link) keep(ctx context.Context, m *messenger, b aicfmac.Bringup, hs *wpa.Handshake, left time.Duration) error {
	const look = time.Second
	said := map[uint16]bool{}
	for began := time.Now(); ctx.Err() == nil && (left == 0 || time.Since(began) < left); {
		l.noteWhatTheFirmwareSaid(m, said)
		eapol, err := m.nextEAPOL(look)
		if errors.Is(err, errNothingCame) {
			continue
		}
		if err != nil {
			return err
		}
		reply, keys, err := hs.Take(eapol)
		if err != nil || keys == nil {
			l.note("a key frame passed over (%v)", err)
			continue
		}
		if err := l.send(m, b, reply); err != nil {
			return err
		}
		if err := l.install(m, b, keys); err != nil {
			return err
		}
		l.note("the group key was renewed (index %d)", keys.GroupIndex)
	}
	return nil
}

// noteWhatTheFirmwareSaid writes down each kind of message the firmware
// sent unasked while the link is kept, the first time it comes (a fault's
// trail when the adapter gives up), and lets them go: all but the word
// that the link has ended, which stays for whoever waits on the link.
func (l *link) noteWhatTheFirmwareSaid(m *messenger, said map[uint16]bool) {
	left := m.kept[:0]
	for _, r := range m.kept {
		if r.ID == aicfmac.MsgDisconnected {
			left = append(left, r) // the link's end: whoever waits for the next frame is to see it
			continue
		}
		if !said[r.ID] && r.ID != aicfmac.MsgScanResult {
			said[r.ID] = true
			l.note("the firmware said %04x (%d bytes: % x)", r.ID, len(r.Params), r.Params[:min(len(r.Params), 12)])
		}
	}
	m.kept = left
}
