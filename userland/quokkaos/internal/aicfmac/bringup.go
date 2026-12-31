package aicfmac

import (
	"fmt"
	"strings"
)

// step is one request of the bring-up and the id its confirmation has.
type step struct {
	name    string
	request []byte
	confirm uint16
}

func plain(name string, request []byte) step {
	return step{name, request, le.Uint16(request[8:]) + 1}
}

// radioSteps are the memory writes a running AIC8800 wants before anything
// else: three words of its system block and the radio's front end.
func radioSteps() []step {
	const system = "system word"
	return []step{
		plain(system, MemoryWrite(0x40500014, 0x00000101)),
		plain(system, MemoryWrite(0x40500018, 0x0000010D)),
		plain(system, MemoryWrite(0x40500004, 0x00000010)),
		plain("radio front end", MaskedWrite(0x40506024, 0x000000FF, 0x000000DF)),
	}
}

func ask(a Asker, s step, least int) ([]byte, error) {
	got, err := a.Ask(s.request, s.confirm)
	if err != nil {
		return nil, fmt.Errorf("%s: %w", s.name, err)
	}
	if len(got) < least {
		return nil, fmt.Errorf("%s: %w (%d bytes)", s.name, ErrShortAnswer, len(got))
	}
	return got, nil
}

func askAll(a Asker, steps ...step) error {
	for _, s := range steps {
		if _, err := ask(a, s, 0); err != nil {
			return err
		}
	}
	return nil
}

// identify readies the radio and reads who the adapter is: whether it has
// 5 GHz, what its firmware calls itself, and its address.
func identify(a Asker, before []step) (Bringup, error) {
	var b Bringup
	if err := askAll(a, append(before, radioSteps()...)...); err != nil {
		return b, err
	}
	stack, err := ask(a, plain("stack start", StackStart()), 1)
	if err != nil {
		return b, err
	}
	b.Has5G = stack[0] != 0
	name, err := ask(a, plain("firmware name", FirmwareName()), 1)
	if err != nil {
		return b, err
	}
	b.Firmware = strings.TrimRight(string(name[1:min(len(name), 1+int(name[0]))]), "\x00")
	if err := askAll(a, plain("transmit power", TxPowerIndex()), plain("radio calibration", RadioCalibrate())); err != nil {
		return b, err
	}
	addr, err := ask(a, plain("address", GetAddress()), 6)
	if err != nil {
		return b, err
	}
	copy(b.Address[:], addr)
	return b, nil
}

// BringUp makes a running adapter a station that can scan: the radio
// readied, the MAC reset, configured, given its channels and started, and
// one station interface made with the adapter's own address. before are
// memory writes a revision of the chip wants first (as whole requests).
func BringUp(a Asker, before [][]byte) (Bringup, error) {
	var first []step
	for _, r := range before {
		first = append(first, plain("chip fix", r))
	}
	b, err := identify(a, first)
	if err != nil {
		return b, err
	}
	err = askAll(a, plain("reset", Reset()), plain("version", Version()), plain("configure", Configure()),
		plain("channels", ChannelConfig(b.Has5G)), plain("start", Start()), plain("coexistence", Coexistence()))
	if err != nil {
		return b, err
	}
	made, err := ask(a, plain("add station", AddStation(b.Address)), 2)
	if err != nil {
		return b, err
	}
	if made[0] != 0 {
		return b, fmt.Errorf("add station: %w (status %d)", ErrRefused, made[0])
	}
	b.Interface = made[1]
	return b, nil
}

// ScanRequest is the scan of every channel the adapter has, and the id that confirms it was taken.
func ScanRequest(b Bringup) (request []byte, confirm uint16) {
	channels := Channels2G4()
	if b.Has5G {
		channels = append(channels, Channels5G()...)
	}
	return ScanStart(b.Interface, channels), MsgScanAccepted
}
