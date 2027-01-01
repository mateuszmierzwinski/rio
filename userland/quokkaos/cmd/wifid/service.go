package main

import (
	"context"
	"errors"
	"fmt"
	"log"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicboot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/aicfmac"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/wpa"
)

const (
	retryAfter = 5 * time.Second
	look       = time.Second      // how often the desk is looked at
	scanEvery  = 20 * time.Second // while no network is joined, the list is heard anew this often
	againAfter = time.Minute      // a join that waits for another wish is still tried again this often: a weak signal can look like a wrong password
)

// errToldAnew ends a link or a wait because the settings changed.
var errToldAnew = errors.New("the settings changed")

// service keeps the system's network on the Wi-Fi network its desk names:
// joined, and joined again whenever the link is lost, following the
// settings as they change, and saying how it stands. It ends when it is
// told to stop or its time is up.
type service struct {
	dev     device
	files   aicboot.FileReader
	keys    keyStore
	random  randomSource
	sleep   aicboot.Sleeper
	logger  *log.Logger
	desk    desk
	hold    time.Duration // 0: until stopped
	oneWish bool          // a run from the command line: a fault no retry would mend ends it
	told    settings
	started bool     // the adapter's firmware is known to run
	st      *station // the adapter brought up; nil until it is, and after it is lost
	heard   []aicfmac.Network
	joined  *link
	lastSay string
	spot    *hotspot // the access point, while the adapter is one
	// afterHotspot is run once the adapter is an access point and again when
	// it is none: Internet sharing is put in force anew (its output may be
	// the hotspot, which was not there to be shared to before). nil: nothing.
	afterHotspot func()
	// gate opens or shuts the kernel's gate on the hotspot's interface: on while
	// an open hotspot is up, so that its guests meet the welcome page. nil: none.
	gate func(on bool)
}

// serve follows the settings, round after round. It ends when the context
// does or the time is up (nil), or, for a run from the command line, when
// the network's key is missing or wrong.
func (s *service) serve(ctx context.Context) error {
	for began := time.Now(); ctx.Err() == nil && (s.hold == 0 || time.Since(began) < s.hold); {
		left := time.Duration(0)
		if s.hold != 0 {
			left = s.hold - time.Since(began)
		}
		s.told = s.desk.Settings()
		err := s.round(ctx, left)
		if err == nil || errors.Is(err, errToldAnew) || ctx.Err() != nil {
			continue
		}
		if s.oneWish && waitsForAnotherWish(err) {
			return err
		}
		s.sayOnce(fmt.Sprintf("not joined (%v); trying again every %v", err, retryAfter))
		s.sleep.Sleep(retryAfter)
	}
	s.st, s.heard = nil, nil
	s.post(stateStopped) // whoever reads the status is not left with one that is no longer true
	return nil
}

// sayOnce logs a line unless it is the one logged last: a card that is
// not there is tried for every few seconds, and said once.
func (s *service) sayOnce(line string) {
	if line != s.lastSay {
		s.lastSay = line
		s.logger.Print(line)
	}
}

// round does what the settings ask, once: the adapter readied, then the
// radio left alone, or the networks listened for, or one joined and kept.
// A fault is posted as the state it shows as.
func (s *service) round(ctx context.Context, left time.Duration) error {
	err := s.ready()
	if err == nil {
		err = s.follow(ctx, left)
	}
	if err != nil && !errors.Is(err, errToldAnew) {
		s.lost(err)
		s.post(stateOf(err))
	}
	if waitsForAnotherWish(err) && !s.oneWish && s.st != nil {
		if left == 0 || left > againAfter {
			left = againAfter
		}
		return s.wait(ctx, stateOf(err), left)
	}
	return err
}

// follow is a round's work with the adapter ready.
func (s *service) follow(ctx context.Context, left time.Duration) error {
	if s.told.off {
		return s.wait(ctx, stateOff, left)
	}
	if s.told.hotspot {
		return s.offer(ctx, left)
	}
	if s.told.network == "" {
		return s.wait(ctx, stateIdle, left)
	}
	psk, err := s.keys.Load(s.told.network)
	if err != nil {
		return err
	}
	return s.once(ctx, psk, left)
}

// ready brings the adapter to a station, once for as long as it stays.
func (s *service) ready() error {
	if s.st != nil {
		return nil
	}
	if !s.started {
		if err := startFirmware(s.dev, s.files, s.logger); err != nil {
			return err
		}
		s.started = true
	}
	m, b, err := bringUp(s.dev, s.files, s.logger)
	if err != nil {
		s.started = !errors.Is(err, errNoAdapter) && !errors.Is(err, errNothingCame) // silent or gone: begun again from its firmware
		return err
	}
	m.say = func(text string) { s.logger.Printf("firmware: %s", text) }
	s.st = &station{m: m, b: b}
	return nil
}

// lost forgets the station when a fault says the adapter went, or fell silent.
func (s *service) lost(err error) {
	if errors.Is(err, errNoAdapter) {
		s.st, s.started, s.heard = nil, false, nil
	} else if errors.Is(err, errNothingCame) {
		s.st = nil
	}
}

// post shows how the service stands.
func (s *service) post(state string) {
	out := status{off: s.told.off, state: state, network: s.told.network}
	if s.st != nil {
		a := s.st.b.Address
		out.adapter, out.firmware = true, s.st.b.Firmware
		out.address = fmt.Sprintf("%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5])
	}
	if s.joined != nil {
		out.channel, out.signal = aicfmac.ChannelNumber(s.joined.net.MHz), int(s.joined.net.RSSI)
	}
	if s.spot != nil {
		out.network, out.channel, out.stations = s.spot.ap.SSID, s.spot.ap.Channel, s.spot.joined()
	}
	out.heard = listed(s.joinedFirst(), func(ssid string) bool {
		_, err := s.keys.Load(ssid)
		return err == nil
	})
	s.desk.Post(out)
}

// joinedFirst is what was heard with the access point joined put first, so
// that its network is listed as it is joined (its band, its signal) and
// not as another of its access points is heard.
func (s *service) joinedFirst() []aicfmac.Network {
	if s.joined == nil {
		return s.heard
	}
	return append([]aicfmac.Network{s.joined.net}, s.heard...)
}

// listen hears the networks anew and posts them.
func (s *service) listen(state string) error {
	nets, err := scan(s.st.m, s.st.b)
	if err != nil {
		return err
	}
	s.heard = nets
	s.refreshJoined()
	s.post(state)
	return nil
}

// refreshJoined takes the joined access point's signal from the last scan.
func (s *service) refreshJoined() {
	for _, n := range s.heard {
		if s.joined != nil && n.BSSID == s.joined.net.BSSID {
			s.joined.net.RSSI = n.RSSI
		}
	}
}

// wait stays in a state where no network is joined until the settings
// change (errToldAnew), the context ends or the time is up (nil), or the
// adapter goes. Unless the radio is off the networks are heard every
// scanEvery, and at once when a fresh list is asked for.
func (s *service) wait(ctx context.Context, state string, left time.Duration) error {
	s.post(state)
	var heardAt time.Time
	for began := time.Now(); ctx.Err() == nil && (left == 0 || time.Since(began) < left); {
		if s.desk.Changed() {
			return errToldAnew
		}
		if asked := s.desk.ScanAsked(); !s.told.off && (asked || time.Since(heardAt) >= scanEvery) {
			if err := s.listen(state); err != nil {
				return err
			}
			heardAt = time.Now()
		}
		if err := s.st.m.take(look); err != nil && !errors.Is(err, errNothingCame) {
			return err
		}
	}
	return nil
}

// once joins, gives the link to the kernel and keeps it until it is lost,
// the settings change, the context ends or `left` has passed (0: no limit).
func (s *service) once(ctx context.Context, psk [32]byte, left time.Duration) error {
	m, b := s.st.m, s.st.b
	s.post(stateJoining)
	nets, err := scan(m, b)
	if err != nil {
		return err
	}
	s.heard = nets
	l, hs, err := join(m, b, nets, wanted{ssid: s.told.network, only: s.told.only}, psk, s.random, s.logger)
	if err != nil {
		return err
	}
	l.note = s.logger.Printf
	if err := l.carry(m, b, s.told.keepAddress); err != nil {
		return err
	}
	s.joined = l
	s.sayOnce(fmt.Sprintf("joined on channel %d: the system's network is carried by Wi-Fi", aicfmac.ChannelNumber(l.net.MHz)))
	s.post(stateJoined)
	err = l.keep(ctx, m, hs, left, s.whileJoined)
	s.joined = nil
	_ = s.dev.Write(linkDown, nil)
	_, _ = m.Ask(aicfmac.Disconnect(b.Interface), aicfmac.MsgDisconnect+1)
	return err
}

// whileJoined is looked at about once a second while a link is kept: it
// ends the link when the settings changed, and hears the networks anew
// when a fresh list was asked for.
func (s *service) whileJoined() error {
	if s.desk.Changed() {
		return errToldAnew
	}
	if s.desk.ScanAsked() {
		return s.listen(stateJoined)
	}
	return nil
}

// keep serves the link until the context ends or the time is up (nil), or
// the access point drops the station or `meanwhile` says to stop (an
// error): a renewed group key is taken and installed meanwhile.
func (l *link) keep(ctx context.Context, m *messenger, hs *wpa.Handshake, left time.Duration, meanwhile func() error) error {
	said := map[uint16]bool{}
	for began := time.Now(); ctx.Err() == nil && (left == 0 || time.Since(began) < left); {
		l.noteWhatTheFirmwareSaid(m, said)
		if err := meanwhile(); err != nil {
			return err
		}
		eapol, err := m.nextEAPOL(look)
		if errors.Is(err, errNothingCame) {
			continue
		}
		if err != nil {
			return err
		}
		if err := l.rekey(m, hs, eapol); err != nil {
			return err
		}
	}
	return nil
}

// rekey answers a key frame that came on a kept link and installs the
// group key it renews; a frame the handshake refuses is passed over.
func (l *link) rekey(m *messenger, hs *wpa.Handshake, eapol []byte) error {
	reply, keys, err := hs.Take(eapol)
	if err != nil || keys == nil {
		l.note("a key frame passed over (%v)", err)
		return nil
	}
	if err := l.send(m, l.b, reply); err != nil {
		return err
	}
	if err := l.install(m, l.b, keys); err != nil {
		return err
	}
	l.note("the group key was renewed (index %d)", keys.GroupIndex)
	return nil
}

// noteWhatTheFirmwareSaid writes down each kind of message the firmware
// sent unasked while the link is kept, the first time it comes (a fault's
// trail when the adapter gives up), and lets them go: all but the word
// that the link has ended, which stays for whoever waits on the link, and
// what a scan brings, which is the scan's to gather.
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

// hotspotOf makes the access point the settings ask for, not yet begun.
func (s *service) hotspotOf(psk [32]byte) *hotspot {
	channel := s.told.hotspotChannel
	if channel == 0 {
		channel = defaultAPChannel
	}
	return &hotspot{
		m: s.st.m, psk: psk, random: s.random, note: s.logger.Printf, now: time.Now,
		ap:      aicfmac.AccessPoint{SSID: s.told.hotspotName, Address: s.st.b.Address, Channel: channel, Open: s.told.hotspotOpen},
		clients: map[aicfmac.Address]*client{},
	}
}

// offer makes the adapter an access point and serves its stations until
// the settings change (errToldAnew), the context ends or the time is up
// (nil), or the adapter goes. The adapter is a station again afterwards.
func (s *service) offer(ctx context.Context, left time.Duration) error {
	if !plainName(s.told.hotspotName) || len(s.told.hotspotName) > 32 {
		return s.wait(ctx, stateHotspotNoKey, left)
	}
	psk, err := s.keys.Load(s.told.hotspotName)
	if err != nil && !s.told.hotspotOpen {
		return s.wait(ctx, stateHotspotNoKey, left)
	}
	h := s.hotspotOf(psk)
	if err := h.begin(s.st.b.Interface); err != nil {
		s.st = nil // the adapter's interfaces are not known any more: it is brought up anew
		return err
	}
	s.spot = h
	s.sayOnce(fmt.Sprintf("offering a network on channel %d", h.ap.Channel))
	s.hotspotChanged()
	err = s.serveStations(ctx, h, left)
	s.spot = nil
	if station, endErr := h.end(); endErr == nil {
		s.st.b.Interface = station
	} else {
		s.st = nil
	}
	s.hotspotChanged()
	return err
}

// hotspotChanged runs what follows the access point coming or going:
// Internet sharing put in force anew, then the gate for an open hotspot's guests.
func (s *service) hotspotChanged() {
	if s.afterHotspot != nil {
		s.afterHotspot()
	}
	if s.gate != nil {
		s.gate(s.spot != nil && s.spot.ap.Open)
	}
}

// serveStations is the access point's loop: what came is read about once a
// second at the least, every frame answered, and the status kept true.
func (s *service) serveStations(ctx context.Context, h *hotspot, left time.Duration) error {
	shown := -1
	for began := time.Now(); ctx.Err() == nil && (left == 0 || time.Since(began) < left); {
		if s.desk.Changed() {
			return errToldAnew
		}
		if err := h.m.take(look); err != nil && !errors.Is(err, errNothingCame) {
			return err
		}
		h.frames()
		h.messages()
		h.handshakes()
		if n := h.joined(); n != shown {
			shown = n
			s.post(stateHotspot)
		}
	}
	return nil
}
