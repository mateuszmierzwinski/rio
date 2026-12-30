package main

import (
	"errors"
	"testing"
)

func TestAScriptOfClickDragAndTyping(t *testing.T) {
	ev, err := script(request{click: "5,6", drag: "10,20,130,260", typed: "hi", key: ""})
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
		if _, err := script(request{click: c[0], drag: c[1], typed: "", key: ""}); !errors.Is(err, errScript) {
			t.Errorf("%q %q: %v", c[0], c[1], err)
		}
	}
	for _, typed := range []string{"tab\there", "é", "\x00"} {
		if _, err := script(request{click: "", drag: "", typed: typed, key: ""}); !errors.Is(err, errType) {
			t.Errorf("%q typed: %v", typed, err)
		}
	}
	if ev, err := script(request{click: "", drag: "", typed: "", key: ""}); err != nil || len(ev) != 0 {
		t.Errorf("nothing asked: %v %v", ev, err)
	}
}

// TestAControlShiftChord checks that Control+Shift+v holds both keys round
// the letter, lets them go in the opposite order, and refuses what is not a
// lower-case letter.
func TestAControlShiftChord(t *testing.T) {
	ev, err := script(request{key: "Control+Shift+v"})
	if err != nil || len(ev) != 6 {
		t.Fatalf("%+v %v", ev, err)
	}
	syms := []uint32{0xffe3, 0xffe1, 'v', 'v', 0xffe1, 0xffe3}
	down := []bool{true, true, true, false, false, false}
	for i := range syms {
		if !ev[i].Key || ev[i].Keysym != syms[i] || ev[i].Down != down[i] {
			t.Errorf("event %d: %+v", i, ev[i])
		}
	}
	for _, k := range []string{"Control+Shift+", "Control+Shift+V", "Control+Shift+vv", "Control+Shift+F4"} {
		if _, err := script(request{key: k}); !errors.Is(err, errKey) {
			t.Errorf("%q: %v", k, err)
		}
	}
}

func TestANamedKeyIsPressedLast(t *testing.T) {
	ev, err := script(request{click: "", drag: "", typed: "a", key: "Escape"})
	if err != nil || len(ev) != 4 || ev[2].Keysym != 0xff1b || !ev[2].Down || ev[3].Down || ev[3].Keysym != 0xff1b {
		t.Fatalf("%+v %v", ev, err)
	}
	ev, err = script(request{click: "", drag: "", typed: "", key: "Control+c"})
	if err != nil || len(ev) != 4 || ev[0].Keysym != 0xffe3 || !ev[0].Down || ev[1].Keysym != 'c' || ev[3].Down ||
		ev[3].Keysym != 0xffe3 {
		t.Fatalf("chord %+v %v", ev, err)
	}
	for _, k := range []string{"escape", "F1", "Escape ", "\x00", "Control+", "Control+C", "Control+ab", "Control+1"} {
		if _, err := script(request{click: "", drag: "", typed: "", key: k}); !errors.Is(err, errKey) {
			t.Errorf("%q: %v", k, err)
		}
	}
}

func BenchmarkKeyEvents(b *testing.B) {
	for b.Loop() {
		_, _ = keyEvents("Escape")
	}
}

func TestADoubleClickAndTheWheel(t *testing.T) {
	ev, err := script(request{click: "5,6", double: true, wheel: "7,8,-2"})
	if err != nil || len(ev) != 4+1+4 {
		t.Fatalf("%d events, %v", len(ev), err)
	}
	if ev[2].Buttons != 1 || ev[3].Buttons != 0 || ev[2].X != 5 {
		t.Errorf("second click %+v %+v", ev[2], ev[3])
	}
	if ev[5].Buttons != wheelUp || ev[6].Buttons != 0 || ev[7].Buttons != wheelUp || ev[5].X != 7 {
		t.Errorf("wheel %+v", ev[4:])
	}
	if down, _ := script(request{wheel: "1,1,1"}); len(down) != 3 || down[1].Buttons != wheelDown {
		t.Errorf("down %+v", down)
	}
	for _, bad := range []string{"1,2", "1,2,0", "1,2,101", "1,2,-101", "x"} {
		if _, err := script(request{wheel: bad}); !errors.Is(err, errScript) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func TestAnAltChordAndTheSuperKey(t *testing.T) {
	ev, err := script(request{key: "Alt+F4"})
	if err != nil || len(ev) != 4 || ev[0].Keysym != altL || !ev[0].Down || ev[1].Keysym != 0xffc1 || ev[3].Down {
		t.Fatalf("%+v %v", ev, err)
	}
	if ev, err = script(request{key: "Super"}); err != nil || len(ev) != 2 || ev[0].Keysym != 0xffeb {
		t.Fatalf("%+v %v", ev, err)
	}
	if ev, err = script(request{key: "Super+Up"}); err != nil || len(ev) != 4 || ev[0].Keysym != superL || ev[1].Keysym != 0xff52 || ev[3].Keysym != superL || ev[3].Down {
		t.Fatalf("%+v %v", ev, err)
	}
	for _, bad := range []string{"Alt+", "Alt+x", "Alt+Control+c", "Super+", "Super+Alt+F4"} {
		if _, err := script(request{key: bad}); !errors.Is(err, errKey) {
			t.Errorf("%q: %v", bad, err)
		}
	}
}

func TestAHover(t *testing.T) {
	ev, err := script(request{click: "5,6", move: "70,80"})
	if err != nil || len(ev) != 3 || ev[2].X != 70 || ev[2].Y != 80 || ev[2].Buttons != 0 || ev[2].Key {
		t.Fatalf("%+v %v", ev, err)
	}
	if _, err := script(request{move: "7"}); !errors.Is(err, errScript) {
		t.Fatalf("a bad move: %v", err)
	}
}

func TestARightClickPressesTheRightButton(t *testing.T) {
	ev, err := script(request{click: "5,6", right: true})
	if err != nil || len(ev) != 2 || ev[0].Buttons != 4 || ev[1].Buttons != 0 || ev[0].X != 5 || ev[0].Y != 6 {
		t.Fatalf("a right click: %+v, %v", ev, err)
	}
}

// TestTheScreenshotKeys checks Print and Super+Shift+<digit>: both keys held round the digit, let go in turn.
func TestTheScreenshotKeys(t *testing.T) {
	ev, err := script(request{key: "Print"})
	if err != nil || len(ev) != 2 || ev[0].Keysym != 0xff61 || !ev[0].Down || ev[1].Down {
		t.Fatalf("Print: %+v, %v", ev, err)
	}
	ev, err = script(request{key: "Super+Shift+4"})
	if err != nil || len(ev) != 6 {
		t.Fatalf("%+v, %v", ev, err)
	}
	want := []uint32{0xffeb, 0xffe1, '4', '4', 0xffe1, 0xffeb}
	for i, e := range ev {
		if e.Keysym != want[i] || e.Down != (i < 3) {
			t.Errorf("event %d: %+v", i, e)
		}
	}
	for _, k := range []string{"Super+Shift+", "Super+Shift+a", "Super+Shift+34"} {
		if _, err := script(request{key: k}); err == nil {
			t.Errorf("%q was taken for a chord", k)
		}
	}
}
