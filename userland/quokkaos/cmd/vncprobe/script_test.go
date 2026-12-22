package main

import (
	"errors"
	"testing"
)

func TestAScriptOfClickDragAndTyping(t *testing.T) {
	ev, err := script("5,6", "10,20,130,260", "hi", "")
	if err != nil || len(ev) != 2+2+dragSteps+1+4 {
		t.Fatalf("%d events, %v", len(ev), err)
	}
	if ev[0].X != 5 || ev[0].Buttons != 1 || ev[1].Buttons != 0 {
		t.Errorf("click %+v %+v", ev[0], ev[1])
	}
	last := ev[2+2+dragSteps]
	if last.X != 130 || last.Y != 260 || last.Buttons != 0 || ev[2+1].Buttons != 1 {
		t.Errorf("drag ends %+v", last)
	}
	if !ev[len(ev)-1].Key || ev[len(ev)-1].Keysym != 'i' || ev[len(ev)-1].Down {
		t.Errorf("typing ends %+v", ev[len(ev)-1])
	}
}

func TestABadScriptIsRefused(t *testing.T) {
	for _, c := range [][2]string{{"x", ""}, {"", "1,2,3"}} {
		if _, err := script(c[0], c[1], "", ""); !errors.Is(err, errScript) {
			t.Errorf("%q %q: %v", c[0], c[1], err)
		}
	}
	for _, typed := range []string{"tab\there", "é", "\x00"} {
		if _, err := script("", "", typed, ""); !errors.Is(err, errType) {
			t.Errorf("%q typed: %v", typed, err)
		}
	}
	if ev, err := script("", "", "", ""); err != nil || len(ev) != 0 {
		t.Errorf("nothing asked: %v %v", ev, err)
	}
}

func TestANamedKeyIsPressedLast(t *testing.T) {
	ev, err := script("", "", "a", "Escape")
	if err != nil || len(ev) != 4 || ev[2].Keysym != 0xff1b || !ev[2].Down || ev[3].Down || ev[3].Keysym != 0xff1b {
		t.Fatalf("%+v %v", ev, err)
	}
	ev, err = script("", "", "", "Control+c")
	if err != nil || len(ev) != 4 || ev[0].Keysym != 0xffe3 || !ev[0].Down || ev[1].Keysym != 'c' || ev[3].Down ||
		ev[3].Keysym != 0xffe3 {
		t.Fatalf("chord %+v %v", ev, err)
	}
	for _, k := range []string{"escape", "F1", "Escape ", "\x00", "Control+", "Control+C", "Control+ab", "Control+1"} {
		if _, err := script("", "", "", k); !errors.Is(err, errKey) {
			t.Errorf("%q: %v", k, err)
		}
	}
}

func BenchmarkKeyEvents(b *testing.B) {
	for b.Loop() {
		_, _ = keyEvents("Escape")
	}
}
