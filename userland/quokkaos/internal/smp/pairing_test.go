package smp

import (
	"bytes"
	"errors"
	"testing"
)

var (
	weAre   = Party{Address: [6]byte{1, 2, 3, 4, 5, 6}}
	theyAre = Party{Address: [6]byte{9, 8, 7, 6, 5, 4}, AddressKind: 1}
	ours    = Key{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}
	theirs  = Key{16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1}
)

// device is the other end, made of the same functions the specification's
// samples check: it answers a request, and its confirm is honest unless told
// otherwise.
type device struct {
	response [7]byte
	request  [7]byte
	lies     bool
}

func aMouse() *device {
	return &device{response: [7]byte{OpPairingResponse, ioNoInputNoOutput, 0, authBonding, 16, 0, distEncryption | distIdentity}}
}

func (d *device) confirmUnit() []byte {
	number := theirs
	if d.lies {
		number[0] ^= 1
	}
	check := confirm(Key{}, number, d.request, d.response, weAre, theyAre)
	return append([]byte{OpConfirm}, check[:]...)
}

// upToTheKey runs a pairing to where the link is to be encrypted.
func upToTheKey(t *testing.T, d *device) (*Pairing, Step) {
	t.Helper()
	p, request := Start(weAre, theyAre, ours)
	copy(d.request[:], request)
	step, err := p.Handle(d.response[:])
	if err != nil || len(step.Send) != 1 || step.Send[0][0] != OpConfirm {
		t.Fatalf("after the response: %+v, %v", step, err)
	}
	mine := confirm(Key{}, ours, d.request, d.response, weAre, theyAre)
	if !bytes.Equal(step.Send[0][1:], mine[:]) {
		t.Fatal("this side's confirm is not what the other end would compute")
	}
	if step, err = p.Handle(d.confirmUnit()); err != nil || len(step.Send) != 1 || !bytes.Equal(step.Send[0][1:], ours[:]) {
		t.Fatalf("after the confirm: %+v, %v", step, err)
	}
	step, err = p.Handle(append([]byte{OpRandom}, theirs[:]...))
	if err != nil {
		t.Fatalf("after the random number: %v", err)
	}
	return p, step
}

var (
	ltkUnit      = append([]byte{OpLongTermKey}, bytes.Repeat([]byte{0xaa}, 16)...)
	ltkNameUnit  = []byte{OpKeyIdentity, 0x34, 0x12, 1, 2, 3, 4, 5, 6, 7, 8}
	irkUnit      = append([]byte{OpIdentityKey}, bytes.Repeat([]byte{0xbb}, 16)...)
	identityUnit = []byte{OpIdentityAddress, 0, 6, 5, 4, 3, 2, 1}
)

func TestAPairingFromStartToBond(t *testing.T) {
	p, step := upToTheKey(t, aMouse())
	if !step.Encrypt || step.ShortTermKey != shortTermKey(Key{}, theirs, ours) || step.Done {
		t.Fatalf("%+v", step)
	}
	if step = p.Encrypted(); step.Done {
		t.Fatal("over before the promised keys came")
	}
	for i, unit := range [][]byte{ltkUnit, ltkNameUnit, irkUnit} {
		if step, err := p.Handle(unit); err != nil || step.Done {
			t.Fatalf("key unit %d: %+v, %v", i, step, err)
		}
	}
	step, err := p.Handle(identityUnit)
	b := step.Bond
	if err != nil || !step.Done || !b.HasLongTermKey || !b.HasIdentity || b.EDIV != 0x1234 || b.KeySize != 16 {
		t.Fatalf("%+v, %v", step, err)
	}
	if b.LongTermKey[0] != 0xaa || b.Rand != [8]byte{1, 2, 3, 4, 5, 6, 7, 8} || b.IdentityKey[15] != 0xbb || b.Identity.Address != [6]byte{6, 5, 4, 3, 2, 1} {
		t.Errorf("%+v", b)
	}
	if _, err = p.Handle(ltkUnit); !errors.Is(err, ErrOutOfOrder) {
		t.Errorf("a unit after the end: %v", err)
	}
}

func TestADeviceThatPromisesNoKeys(t *testing.T) {
	d := aMouse()
	d.response[6] = 0
	p, _ := upToTheKey(t, d)
	if step := p.Encrypted(); !step.Done || step.Bond.HasLongTermKey {
		t.Errorf("%+v", step)
	}
}

func TestADeviceWhoseConfirmDoesNotMatch(t *testing.T) {
	d := aMouse()
	d.lies = true
	p, request := Start(weAre, theyAre, ours)
	copy(d.request[:], request)
	_, _ = p.Handle(d.response[:])
	_, _ = p.Handle(d.confirmUnit())
	step, err := p.Handle(append([]byte{OpRandom}, theirs[:]...))
	if !errors.Is(err, ErrConfirm) || step.Encrypt || len(step.Send) != 1 || !bytes.Equal(step.Send[0], []byte{OpFailed, ReasonConfirmFailed}) {
		t.Errorf("%+v, %v", step, err)
	}
}

func TestAShortKeyIsRefused(t *testing.T) {
	d := aMouse()
	d.response[4] = 7
	p, _ := Start(weAre, theyAre, ours)
	step, err := p.Handle(d.response[:])
	if !errors.Is(err, ErrKeySize) || !bytes.Equal(step.Send[0], []byte{OpFailed, ReasonKeySize}) {
		t.Errorf("%+v, %v", step, err)
	}
}

func TestKeysInTheClearAreRefused(t *testing.T) {
	p, _ := upToTheKey(t, aMouse())
	step, err := p.Handle(ltkUnit) // before Encrypted was called
	if !errors.Is(err, ErrOutOfOrder) || step.Done || len(step.Send) != 1 {
		t.Errorf("%+v, %v", step, err)
	}
	if after := p.Encrypted(); after.Done {
		t.Error("the pairing went on after it was ended")
	}
}

func TestUnitsOutOfPlace(t *testing.T) {
	for name, unit := range map[string][]byte{
		"a confirm before the response":  append([]byte{OpConfirm}, make([]byte, 16)...),
		"a response cut short":           {OpPairingResponse, 3, 0, 1, 16, 0},
		"nothing":                        nil,
		"a request, to the one who asks": {OpPairingRequest, 3, 0, 1, 16, 0, 3},
	} {
		p, _ := Start(weAre, theyAre, ours)
		if _, err := p.Handle(unit); !errors.Is(err, ErrOutOfOrder) {
			t.Errorf("%s: %v", name, err)
		}
	}
	p, _ := upToTheKey(t, aMouse())
	_ = p.Encrypted()
	for name, unit := range map[string][]byte{
		"the key's name before the key":  ltkNameUnit,
		"a signing key nobody asked for": append([]byte{OpSigningKey}, make([]byte, 16)...),
	} {
		q := *p
		if _, err := q.Handle(unit); !errors.Is(err, ErrOutOfOrder) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestTheOtherDeviceEndsIt(t *testing.T) {
	p, _ := Start(weAre, theyAre, ours)
	var failed FailedError
	if _, err := p.Handle([]byte{OpFailed, 0x05}); !errors.As(err, &failed) || failed.Reason != 0x05 || failed.Error() == "" {
		t.Errorf("%v", err)
	}
	if _, err := p.Handle(aMouse().response[:]); !errors.Is(err, ErrOutOfOrder) {
		t.Errorf("a response after the end: %v", err)
	}
}
