package main

import (
	"errors"
	"fmt"
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

// errNoChange is a key whose press changed nothing on the screen in time.
var errNoChange = errors.New("vncprobe: the screen did not change within two seconds of the key")

// keyToPixel is the measurement behind -keylatency: a key sent through the
// server, and the time until the framebuffer's rows change.
type keyToPixel struct {
	fb     io.ReaderAt // the framebuffer device, read where the screen is
	offset int64       // of the first watched byte of the first row
	stride int64       // bytes from a row to the next
	rows   int         // how many rows are watched
	bytes  int         // of each row, from its offset: the window typed into, not what plays beside it
	send   func(keysym uint32) error
}

// latencySummary is what a run of presses took.
type latencySummary struct {
	presses int
	average time.Duration
	worst   time.Duration
}

// once presses the key and says how long the watched rows took to change:
// counted from before the key was handed to the server (too long by the
// server's login, which a keyboard does not have) and from after it had
// been (too short by what the desktop did meanwhile). The truth is between.
func (k keyToPixel) once(keysym uint32) (fromAsking, fromSent time.Duration, err error) {
	before := make([]byte, k.rows*k.bytes)
	now := make([]byte, k.rows*k.bytes)
	if err := k.read(before); err != nil {
		return 0, 0, err
	}
	asked := time.Now()
	if err := k.send(keysym); err != nil {
		return 0, 0, err
	}
	sent := time.Now()
	for time.Since(sent) < 2*time.Second {
		if err := k.read(now); err != nil {
			return 0, 0, err
		}
		if string(now) != string(before) {
			return time.Since(asked), time.Since(sent), nil
		}
		time.Sleep(500 * time.Microsecond)
	}
	return 0, 0, errNoChange
}

// read fills into with the watched part of each watched row.
func (k keyToPixel) read(into []byte) error {
	for r := range k.rows {
		if _, err := k.fb.ReadAt(into[r*k.bytes:(r+1)*k.bytes], k.offset+int64(r)*k.stride); err != nil {
			return err
		}
	}
	return nil
}

// String is "average 3.1 ms, worst 9.0 ms".
func (s latencySummary) String() string {
	return fmt.Sprintf("average %.1f ms, worst %.1f ms", float64(s.average.Microseconds())/1e3,
		float64(s.worst.Microseconds())/1e3)
}

// summarize is the average and the worst of the times taken.
func summarize(took []time.Duration) latencySummary {
	s := latencySummary{presses: len(took)}
	var total time.Duration
	for _, t := range took {
		total += t
		if t > s.worst {
			s.worst = t
		}
	}
	if len(took) > 0 {
		s.average = total / time.Duration(len(took))
	}
	return s
}

// backSpace is BackSpace's keysym.
const backSpace = 0xff08

// keyAt is the key of press i: a letter, then BackSpace to take it away
// again, so that the line typed into is as it was after every second press.
func keyAt(i int) uint32 {
	if i%2 == 1 {
		return backSpace
	}
	return uint32('a' + (i/2)%26) // #nosec G115 -- a letter
}

// run presses a letter and BackSpace in turn, `presses` keys in all, a
// quarter of a second apart, and prints the summary of both bounds.
func (k keyToPixel) run(presses int) error {
	most := make([]time.Duration, 0, presses)
	least := make([]time.Duration, 0, presses)
	for i := range presses {
		fromAsking, fromSent, err := k.once(keyAt(i))
		if err != nil {
			return err
		}
		most, least = append(most, fromAsking), append(least, fromSent)
		time.Sleep(250 * time.Millisecond)
	}
	fmt.Printf("vncprobe: key to pixel, %d presses: at most %s; at least %s\n", presses, summarize(most), summarize(least))
	return nil
}

// sendKeyThrough is one key pressed and released through the server.
func sendKeyThrough(addr string, pw []byte) func(uint32) error {
	return func(keysym uint32) error {
		return rfb.Interact(addr, pw, 10*time.Second, press(keysym))
	}
}
