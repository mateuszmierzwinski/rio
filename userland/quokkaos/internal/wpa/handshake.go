package wpa

// NewHandshake begins the station's side for one association: the key the
// passphrase made, the two addresses, and this station's fresh random number.
func NewHandshake(pmk [32]byte, ap, station Address, snonce Nonce) *Handshake {
	return &Handshake{pmk: pmk, ap: ap, station: station, snonce: snonce}
}

// Done says whether the four messages have passed.
func (h *Handshake) Done() bool { return h.done }

// fresh takes a frame's counter: it must be above the last one taken.
func (h *Handshake) fresh(f Frame) bool {
	if h.seen && f.Replay <= h.replay {
		return false
	}
	return true
}

func (h *Handshake) took(f Frame) {
	h.replay, h.seen = f.Replay, true
}

const (
	kindMask     = infoPairwise | infoAck | infoMIC | infoSecure | infoInstall
	kindFirst    = infoPairwise | infoAck
	kindThird    = infoPairwise | infoAck | infoMIC | infoSecure | infoInstall
	kindGroup    = infoAck | infoMIC | infoSecure
	replySecond  = infoSHA1AES | infoPairwise | infoMIC
	replyFourth  = infoSHA1AES | infoPairwise | infoMIC | infoSecure
	replyToGroup = infoSHA1AES | infoMIC | infoSecure
)

// Take takes one EAPOL-Key frame from the access point and gives the
// frame to send back, and the keys to install when the frame brought some.
// A frame that is refused changes nothing.
func (h *Handshake) Take(eapol []byte) (reply []byte, keys *Keys, err error) {
	f, err := ParseFrame(eapol)
	if err != nil {
		return nil, nil, err
	}
	if f.Info&infoVersionMask != infoSHA1AES {
		return nil, nil, ErrNotThisKind
	}
	if !h.fresh(f) {
		return nil, nil, ErrReplayed
	}
	switch f.Info & kindMask {
	case kindFirst:
		return h.first(f), nil, nil
	case kindThird:
		return h.third(f)
	case kindGroup:
		return h.group(f)
	}
	return nil, nil, ErrUnexpected
}

// first answers the first message: the access point's random number makes
// the keys, and the second message proves this station has them.
func (h *Handshake) first(f Frame) []byte {
	h.kck, h.kek, h.tk = PairwiseKeys(h.pmk, h.ap, h.station, f.Nonce, h.snonce)
	h.havePTK = true
	h.took(f)
	return BuildFrame(replySecond, f.Replay, h.snonce, RSNElement, h.kck)
}

// wrappedGroupKey proves a frame and takes the group key out of its data.
func (h *Handshake) wrappedGroupKey(f Frame) (Key, byte, error) {
	if !h.havePTK {
		return Key{}, 0, ErrUnexpected
	}
	if !micOK(h.kck, f) {
		return Key{}, 0, ErrBadMIC
	}
	if f.Info&infoEncrypted == 0 {
		return Key{}, 0, ErrNoGroupKey
	}
	data, err := Unwrap(h.kek, f.Data)
	if err != nil {
		return Key{}, 0, err
	}
	return GroupKey(data)
}

// third answers the third message: it proves the access point has the
// keys too and brings the group key; the fourth message says so.
func (h *Handshake) third(f Frame) ([]byte, *Keys, error) {
	group, index, err := h.wrappedGroupKey(f)
	if err != nil {
		return nil, nil, err
	}
	h.took(f)
	h.done = true
	tk := h.tk
	return BuildFrame(replyFourth, f.Replay, Nonce{}, nil, h.kck), &Keys{Pairwise: &tk, Group: group, GroupIndex: index}, nil
}

// group answers a renewed group key, any time after the four messages.
func (h *Handshake) group(f Frame) ([]byte, *Keys, error) {
	if !h.done {
		return nil, nil, ErrUnexpected
	}
	group, index, err := h.wrappedGroupKey(f)
	if err != nil {
		return nil, nil, err
	}
	h.took(f)
	return BuildFrame(replyToGroup, f.Replay, Nonce{}, nil, h.kck), &Keys{Group: group, GroupIndex: index}, nil
}
