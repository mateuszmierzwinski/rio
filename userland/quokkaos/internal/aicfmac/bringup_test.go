package aicfmac

import (
	"errors"
	"testing"
)

// firmware answers the bring-up's requests as a running adapter would.
type firmware struct {
	asked   []uint16
	answers map[uint16][]byte
	silent  uint16 // the request it does not answer
}

func (f *firmware) Ask(request []byte, confirm uint16) ([]byte, error) {
	id := le.Uint16(request[8:])
	f.asked = append(f.asked, id)
	if id == f.silent {
		return nil, errors.New("no answer")
	}
	if confirm != id+1 {
		return nil, errors.New("an odd confirmation asked for")
	}
	return f.answers[id], nil
}

func running() *firmware {
	name := append([]byte{5}, []byte("v1.23 and more")...)
	return &firmware{silent: 0xffff, answers: map[uint16][]byte{
		MsgStackStart: {1, 0}, MsgFirmwareName: name, MsgGetAddress: {2, 4, 6, 8, 10, 12}, MsgAddInterface: {0, 3},
	}}
}

func TestBringUp(t *testing.T) {
	f := running()
	b, err := BringUp(f, [][]byte{MemoryWrite(0x40040000, 1)})
	if err != nil {
		t.Fatal(err)
	}
	if b.Firmware != "v1.23" || b.Address != (Address{2, 4, 6, 8, 10, 12}) || !b.Has5G || b.Interface != 3 {
		t.Fatalf("%+v", b)
	}
	want := []uint16{MsgMemoryWrite, MsgMemoryWrite, MsgMemoryWrite, MsgMemoryWrite, MsgMaskedWrite, MsgStackStart, MsgFirmwareName,
		MsgTxPowerIndex, MsgRadioCalibrate, MsgGetAddress, MsgReset, MsgVersion, MsgConfigure, MsgChannels, MsgStart, MsgSetCoexistence, MsgAddInterface}
	if len(f.asked) != len(want) {
		t.Fatalf("asked %04x", f.asked)
	}
	for i := range want {
		if f.asked[i] != want[i] {
			t.Fatalf("request %d is %04x, want %04x", i, f.asked[i], want[i])
		}
	}
	request, confirm := ScanRequest(b)
	if confirm != MsgScanAccepted || request[16+367] != 39 || request[16+366] != 3 {
		t.Fatalf("scan: confirm %04x, %d channels", confirm, request[16+367])
	}
	b.Has5G = false
	if request, _ := ScanRequest(b); request[16+367] != 14 {
		t.Fatalf("2.4 GHz alone scans %d channels", request[16+367])
	}
}

func TestBringUpStopsAtWhatGoesWrong(t *testing.T) {
	for name, change := range map[string]func(*firmware){
		"a silent firmware":   func(f *firmware) { f.silent = MsgConfigure },
		"a silent radio":      func(f *firmware) { f.silent = MsgMaskedWrite },
		"no address":          func(f *firmware) { f.answers[MsgGetAddress] = []byte{1, 2} },
		"no name":             func(f *firmware) { f.answers[MsgFirmwareName] = nil },
		"no word of 5 GHz":    func(f *firmware) { f.answers[MsgStackStart] = nil },
		"no interface":        func(f *firmware) { f.answers[MsgAddInterface] = []byte{0} },
		"the calibration":     func(f *firmware) { f.silent = MsgRadioCalibrate },
		"the last, add":       func(f *firmware) { f.silent = MsgAddInterface },
		"the stack's start":   func(f *firmware) { f.silent = MsgStackStart },
		"the firmware's name": func(f *firmware) { f.silent = MsgFirmwareName },
		"the address":         func(f *firmware) { f.silent = MsgGetAddress },
	} {
		f := running()
		change(f)
		if _, err := BringUp(f, nil); err == nil {
			t.Errorf("%s: brought up all the same", name)
		}
	}
	f := running()
	f.answers[MsgAddInterface] = []byte{7, 0}
	if _, err := BringUp(f, nil); !errors.Is(err, ErrRefused) {
		t.Fatalf("a refused interface: %v", err)
	}
	f = running()
	f.answers[MsgStackStart] = []byte{0, 0}
	f.answers[MsgFirmwareName] = []byte{200, 'a', 'b'} // a length past what came
	if b, err := BringUp(f, nil); err != nil || b.Has5G || b.Firmware != "ab" {
		t.Fatalf("%+v %v", b, err)
	}
}
