package main

import (
	"errors"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/hci"
)

func TestTaskFrom(t *testing.T) {
	if got, err := taskFrom(0, "", false); err != nil || got.connect || got.listenFor != 0 {
		t.Errorf("nothing asked: %+v, %v", got, err)
	}
	if got, err := taskFrom(6*time.Second, "", false); err != nil || got.listenFor != 6*time.Second {
		t.Errorf("listening: %+v, %v", got, err)
	}
	got, err := taskFrom(0, "a1:b2:c3:d4:e5:f6", true)
	if err != nil || !got.connect || got.peerKind != 1 || got.peer != (hci.Address{0xf6, 0xe5, 0xd4, 0xc3, 0xb2, 0xa1}) {
		t.Errorf("a device: %+v, %v", got, err)
	}
	if got, err = taskFrom(0, "a1:b2:c3:d4:e5:f6", false); err != nil || got.peerKind != 0 {
		t.Errorf("a public address: %+v, %v", got, err)
	}
}

func TestTaskFromWhatCannotBeDone(t *testing.T) {
	for name, tc := range map[string]struct {
		listen time.Duration
		peer   string
		want   error
	}{
		"listening for ever":  {2 * time.Minute, "", errListenRange},
		"listening backwards": {-time.Second, "", errListenRange},
		"two things at once":  {time.Second, "a1:b2:c3:d4:e5:f6", errOneTask},
		"not an address":      {0, "workstation", hci.ErrNotAnAddress},
	} {
		if _, err := taskFrom(tc.listen, tc.peer, false); !errors.Is(err, tc.want) {
			t.Errorf("%s: %v", name, err)
		}
	}
}

func TestInquiryUnits(t *testing.T) {
	for d, want := range map[time.Duration]byte{0: 1, time.Second: 1, 5 * time.Second: 4, time.Minute: 0x2f, time.Hour: 0x30, -time.Hour: 1} {
		if got := inquiryUnits(d); got != want {
			t.Errorf("%s: %d, want %d", d, got, want)
		}
	}
}

func BenchmarkInquiryUnits(b *testing.B) {
	for b.Loop() {
		_ = inquiryUnits(5 * time.Second)
	}
}

func BenchmarkTaskFrom(b *testing.B) {
	for b.Loop() {
		_, _ = taskFrom(0, "a1:b2:c3:d4:e5:f6", true)
	}
}
