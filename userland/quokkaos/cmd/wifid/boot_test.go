package main

import (
	"errors"
	"io"
	"log"
	"testing"
	"time"
)

// fakeDevice gives the packets it was made with, then nothing.
type fakeDevice struct {
	packets []packet
	written [][]byte
}

func (f *fakeDevice) Write(to byte, transfer []byte) error {
	f.written = append(f.written, append([]byte{to}, transfer...))
	return nil
}

func (f *fakeDevice) Read(time.Duration) (packet, error) {
	if len(f.packets) == 0 {
		return packet{}, errNothingCame
	}
	p := f.packets[0]
	f.packets = f.packets[1:]
	return p, nil
}

func (f *fakeDevice) Close() error { return nil }

type noFiles struct{}

func (noFiles) ReadFirmware(string) ([]byte, error) { return nil, errors.New("no files") }

func TestWaitForTheAdapter(t *testing.T) {
	dev := &fakeDevice{packets: []packet{{kind: packetWent}, {kind: packetCame, product: productBoot}, {kind: packetCame, product: productRunning}}}
	if got, err := waitFor(dev, time.Second, productRunning); err != nil || got != productRunning {
		t.Fatalf("waited for the running one: %04x %v", got, err)
	}
	if _, err := waitFor(&fakeDevice{}, time.Second, productBoot); !errors.Is(err, errNoAdapter) {
		t.Fatalf("no adapter: %v", err)
	}
}

func TestARunningAdapterIsLeftAlone(t *testing.T) {
	dev := &fakeDevice{packets: []packet{{kind: packetCame, product: productRunning}}}
	if err := startFirmware(dev, noFiles{}, log.New(io.Discard, "", 0)); err != nil || len(dev.written) != 0 {
		t.Fatalf("err %v, %d transfers written", err, len(dev.written))
	}
}

func TestAnAdapterThatDoesNotAnswerIsAnError(t *testing.T) {
	dev := &fakeDevice{packets: []packet{{kind: packetCame, product: productBoot}}}
	if err := startFirmware(dev, noFiles{}, log.New(io.Discard, "", 0)); err == nil {
		t.Fatal("a silent adapter passed for a ready one")
	}
	if len(dev.written) != 1 || dev.written[0][0] != toData {
		t.Fatalf("written: %v", dev.written)
	}
}

func TestTheBootLinkKeepsWhatIsNoTransfer(t *testing.T) {
	l := &bootLink{dev: &fakeDevice{packets: []packet{{kind: packetWent}, {kind: packetBytes, bytes: []byte{1, 2}}}}}
	got, err := l.Receive(time.Second)
	if err != nil || len(got) != 2 || len(l.seen) != 1 || l.seen[0].kind != packetWent {
		t.Fatalf("got % x, err %v, seen %+v", got, err, l.seen)
	}
}

func TestRadioOff(t *testing.T) {
	quiet := log.New(io.Discard, "", 0)
	running := &fakeDevice{packets: []packet{{kind: packetCame, product: productRunning}, {kind: packetWent}, {kind: packetCame, product: productBoot}}}
	if err := radioOff(running, quiet); err != nil || len(running.written) != 1 || running.written[0][0] != toMessages {
		t.Fatalf("a running adapter: %v, written %v", err, running.written)
	}
	if w := running.written[0]; w[9] != 0x0D || w[17] != 0xd0 || w[21] != 3 {
		t.Fatalf("the request: % x", w)
	}
	waiting := &fakeDevice{packets: []packet{{kind: packetCame, product: productBoot}}}
	if err := radioOff(waiting, quiet); err != nil || len(waiting.written) != 0 {
		t.Fatalf("one that waits already: %v", err)
	}
	stuck := &fakeDevice{packets: []packet{{kind: packetCame, product: productRunning}}}
	if err := radioOff(stuck, quiet); err == nil {
		t.Fatal("an adapter that stayed was said to be off")
	}
	if err := radioOff(&fakeDevice{}, quiet); !errors.Is(err, errNoAdapter) {
		t.Fatalf("no adapter: %v", err)
	}
}

// standingDevice is a device with nothing to read that says what is plugged in.
type standingDevice struct {
	fakeDevice
	product uint16
	there   bool
}

func (s *standingDevice) Present() (uint16, bool) { return s.product, s.there }

func TestAnAdapterWhoseComingWasMissedIsFoundByAsking(t *testing.T) {
	dev := &standingDevice{product: productBoot, there: true}
	if got, err := waitFor(dev, 10*time.Millisecond, productBoot, productRunning); err != nil || got != productBoot {
		t.Fatalf("there, its coming never read: %04x %v", got, err)
	}
	if _, err := waitFor(dev, 10*time.Millisecond, productRunning); !errors.Is(err, errNoAdapter) {
		t.Fatalf("there as another product than the one wanted: %v", err)
	}
	dev.there = false
	if _, err := waitFor(dev, 10*time.Millisecond, productBoot); !errors.Is(err, errNoAdapter) {
		t.Fatalf("not there: %v", err)
	}
}

func TestTheKernelsAccountOfTheAdapter(t *testing.T) {
	for text, want := range map[string]uint16{
		"present: yes\ndevice: 4\nproduct: 8800\nheld: yes\n": 0x8800,
		"present: yes\nproduct: 8801\n":                       0x8801,
		"present: no\nproduct: 8801\n":                        0,
		"present: yes\n":                                      0,
		"":                                                    0,
		"present: yes\nproduct: zz\n":                         0,
	} {
		got, there := presentIn(text)
		if there != (want != 0) || (there && got != want) {
			t.Errorf("%q: %04x %v", text, got, there)
		}
	}
}

func BenchmarkPresentIn(b *testing.B) {
	for b.Loop() {
		_, _ = presentIn("present: yes\ndevice: 4\nproduct: 8800\nheld: yes\n")
	}
}
