package wpa

// The access point's side of the key handshake (IEEE 802.11-2020, 12.7.6):
// it sends the first and third messages and takes the second and fourth.
// For RIO's own access point (plan K11.6).

const (
	offKeyLength = eapolHead + 3
	sendFirst    = infoSHA1AES | infoPairwise | infoAck
	sendThird    = infoSHA1AES | infoPairwise | infoInstall | infoAck | infoMIC | infoSecure | infoEncrypted
	kindSecond   = infoPairwise | infoMIC
	kindFourth   = infoPairwise | infoMIC | infoSecure
	kdePadding   = 0xdd
)

// Where an access point's handshake with one station stands.
const (
	waitsForSecond = iota
	waitsForFourth
	finished
)

// Authenticator is the access point's side of one station's key handshake.
type Authenticator struct {
	pmk         [32]byte
	ap, station Address
	anonce      Nonce
	element     []byte // the access point's own RSN element, as its beacon has it
	group       Key
	groupIndex  byte
	kck, kek    Key
	tk          Key
	replay      uint64 // the counter of the last frame sent
	state       int
}

// NewAuthenticator begins the access point's side for one station: the
// key the passphrase made, the two addresses, a fresh random number, and
// the group key every station of this network is given.
func NewAuthenticator(pmk [32]byte, ap, station Address, anonce Nonce, group Key, groupIndex byte) *Authenticator {
	return &Authenticator{pmk: pmk, ap: ap, station: station, anonce: anonce, element: RSNElement, group: group, groupIndex: groupIndex}
}

// Done says whether the four messages have passed: the pairwise key is to be installed.
func (a *Authenticator) Done() bool { return a.state == finished }

// PairwiseKey gives the key traffic with the station is ciphered with, once the handshake is done.
func (a *Authenticator) PairwiseKey() Key { return a.tk }

// keyFrame makes a key frame of the access point: as BuildFrame, with the
// key's length said, and its integrity code only when its bits say it has one.
func keyFrame(info uint16, replay uint64, nonce Nonce, data []byte, kck Key) []byte {
	out := BuildFrame(info, replay, nonce, data, kck)
	be.PutUint16(out[offKeyLength:], ccmpKeyBytes)
	var code [micBytes]byte
	if info&infoMIC != 0 {
		copy(out[offMIC:], code[:])
		code = mic(kck, out)
	}
	copy(out[offMIC:], code[:])
	return out
}

// First gives the first message: the access point's random number. Asked
// again (the station did not answer), it gives it anew with the next counter.
func (a *Authenticator) First() []byte {
	if a.state != waitsForSecond {
		return nil
	}
	a.replay++
	return keyFrame(sendFirst, a.replay, a.anonce, nil, Key{})
}

// groupKeyData is the third message's key data before it is wrapped: the
// access point's RSN element, the group key's entry, and padding to whole blocks.
func (a *Authenticator) groupKeyData() []byte {
	data := append([]byte{}, a.element...)
	data = append(data, elementVendor, 6+ccmpKeyBytes, 0x00, 0x0f, 0xac, kdeGTK, a.groupIndex&3, 0)
	data = append(data, a.group[:]...)
	if len(data)%8 != 0 {
		data = append(data, kdePadding)
	}
	for len(data)%8 != 0 {
		data = append(data, 0)
	}
	return data
}

// Take takes one EAPOL-Key frame from the station. The second message is
// answered with the third; the fourth ends the handshake. A frame that is
// refused changes nothing: a wrong password shows as ErrBadMIC at the second.
func (a *Authenticator) Take(eapol []byte) (reply []byte, err error) {
	f, err := ParseFrame(eapol)
	if err != nil {
		return nil, err
	}
	if f.Info&infoVersionMask != infoSHA1AES {
		return nil, ErrNotThisKind
	}
	if f.Replay != a.replay {
		return nil, ErrReplayed
	}
	switch {
	case a.state == waitsForSecond && f.Info&kindMask == kindSecond:
		return a.second(f)
	case a.state == waitsForFourth && f.Info&kindMask == kindFourth:
		return nil, a.fourth(f)
	}
	return nil, ErrUnexpected
}

// second takes the station's random number, makes the keys, proves the
// station has them too, and answers with the group key wrapped.
func (a *Authenticator) second(f Frame) ([]byte, error) {
	kck, kek, tk := PairwiseKeys(a.pmk, a.ap, a.station, a.anonce, f.Nonce)
	if !micOK(kck, f) {
		return nil, ErrBadMIC
	}
	a.kck, a.kek, a.tk = kck, kek, tk
	a.replay++
	a.state = waitsForFourth
	return keyFrame(sendThird, a.replay, a.anonce, Wrap(a.kek, a.groupKeyData()), a.kck), nil
}

// fourth takes the station's word that it has the keys.
func (a *Authenticator) fourth(f Frame) error {
	if !micOK(a.kck, f) {
		return ErrBadMIC
	}
	a.state = finished
	return nil
}
