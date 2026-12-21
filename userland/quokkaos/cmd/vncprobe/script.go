package main

import (
	"errors"
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

// errScript is a -click or -drag that is not numbers.
var errScript = errors.New("vncprobe: -click is x,y and -drag x0,y0,x1,y1")

// dragSteps is how many moves a drag is made of: a desktop sees it move.
const dragSteps = 12

// script turns the flags into a viewer's events: the click, the drag (press,
// moves, release), then each character typed (pressed and released).
func script(click, drag, typed string) ([]rfb.InputEvent, error) {
	var out []rfb.InputEvent
	if click != "" {
		var x, y int
		if _, err := fmt.Sscanf(click, "%d,%d", &x, &y); err != nil {
			return nil, errScript
		}
		out = append(out, rfb.InputEvent{X: x, Y: y, Buttons: 1}, rfb.InputEvent{X: x, Y: y})
	}
	if drag != "" {
		d, err := dragOf(drag)
		if err != nil {
			return nil, err
		}
		out = append(out, d...)
	}
	for _, r := range typed {
		out = append(out, rfb.InputEvent{Key: true, Keysym: uint32(r), Down: true}, rfb.InputEvent{Key: true, Keysym: uint32(r)})
	}
	return out, nil
}

func dragOf(drag string) ([]rfb.InputEvent, error) {
	var x0, y0, x1, y1 int
	if _, err := fmt.Sscanf(drag, "%d,%d,%d,%d", &x0, &y0, &x1, &y1); err != nil {
		return nil, errScript
	}
	out := []rfb.InputEvent{{X: x0, Y: y0}, {X: x0, Y: y0, Buttons: 1}}
	for i := 1; i <= dragSteps; i++ {
		out = append(out, rfb.InputEvent{X: x0 + (x1-x0)*i/dragSteps, Y: y0 + (y1-y0)*i/dragSteps, Buttons: 1})
	}
	return append(out, rfb.InputEvent{X: x1, Y: y1}), nil
}
