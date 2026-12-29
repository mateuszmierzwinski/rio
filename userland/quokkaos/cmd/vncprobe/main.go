// vncprobe connects to a VNC server as a client, the instrument the board
// suite judges vncd with: a wrong password must be refused, the right one
// must get the screen. It retries the connection until -wait passes, so
// it can be started while the board boots.
package main

import (
	"errors"
	"flag"
	"fmt"
	"os"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/passfile"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/pngshot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rfb"
)

var (
	addr       = flag.String("addr", "", "the server, host:port (required)")
	passPath   = flag.String("passfile", "", "file holding the password, mode 0600 (required)")
	wait       = flag.Duration("wait", 90*time.Second, "how long to keep trying to connect")
	save       = flag.String("save", "", "also write the screen to this new PNG file (a screenshot through the server)")
	drag       = flag.String("drag", "", "x0,y0,x1,y1: drag with the left button, before -save (an interactive server)")
	click      = flag.String("click", "", "x,y: a left click, before -drag and -type")
	double     = flag.Bool("double", false, "make -click a double click")
	right      = flag.Bool("right", false, "make -click a click of the right button")
	move       = flag.String("move", "", "x,y: put the pointer there with no button down (a hover), after -click")
	wheel      = flag.String("wheel", "", "x,y,n: n notches of the wheel there, down when positive, after -click")
	typed      = flag.String("type", "", "text to type (ASCII), after -click and -drag")
	keyLatency = flag.Int("keylatency", 0, "press this many letters, one at a time, and time each until the framebuffer's rows change (run on the board, the typing window focused); 0: not")
	fbPath     = flag.String("fb", "/dev/fb0", "with -keylatency: the framebuffer device")
	fbRows     = flag.String("rows", "172,196,5120,200,850", "with -keylatency: first row, last row, bytes a row, first and last column of what is watched (32-bit pixels)")
	key        = flag.String("key", "", "a key to press last: Escape, Return, BackSpace, Tab, F4, Super, Up, Down, Page_Up, Page_Down, Control+<a-z>, Control+Shift+<a-z>, Alt+<name> or Super+<name>")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s -addr HOST:PORT -passfile FILE [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Probes a VNC server: a wrong password refused, then the screen.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if *addr == "" || *passPath == "" {
		flag.Usage()
		os.Exit(1)
	}
	if err := probe(); err != nil {
		fmt.Fprintf(os.Stderr, "vncprobe: %v\n", err)
		os.Exit(1)
	}
}

// probe waits for the server, checks a wrong password is refused, then
// logs in and prints what it saw.
func probe() error {
	if err := untilAnswered(*wait); err != nil {
		return err
	}
	pw, err := passfile.File{Path: *passPath}.Password()
	if err != nil {
		return err
	}
	defer clear(pw)
	res, err := rfb.Probe(*addr, pw, 10*time.Second)
	if err != nil {
		return err
	}
	fmt.Printf("vncprobe: wrong password refused; %dx%d %q, full update %d bytes\n",
		res.Width, res.Height, res.Name, res.UpdateBytes)
	if err := act(pw); err != nil {
		return err
	}
	if *keyLatency > 0 {
		return measureKeys(pw)
	}
	if *save == "" {
		return nil
	}
	time.Sleep(300 * time.Millisecond) // the desktop draws what was done
	return screenshot(pw, *save)
}

// act sends -click, -drag, -type and -key, in that order, when given.
func act(pw []byte) error {
	events, err := script(request{click: *click, double: *double, right: *right, move: *move, wheel: *wheel, drag: *drag, typed: *typed, key: *key})
	if err != nil || len(events) == 0 {
		return err
	}
	if err := rfb.Interact(*addr, pw, 10*time.Second, events); err != nil {
		return err
	}
	fmt.Printf("vncprobe: sent %d input events\n", len(events))
	return nil
}

// measureKeys runs -keylatency: keys through the server, the framebuffer
// read directly.
func measureKeys(pw []byte) error {
	var first, last, stride, left, right int
	n, err := fmt.Sscanf(*fbRows, "%d,%d,%d,%d,%d", &first, &last, &stride, &left, &right)
	if err != nil || n != 5 || last <= first || stride <= 0 || right <= left || right*4 > stride {
		return errRows
	}
	fb, err := os.Open(*fbPath) // #nosec G304 -- the device the operator names
	if err != nil {
		return err
	}
	defer fb.Close() //nolint:errcheck // read-only
	k := keyToPixel{fb: fb, offset: int64(first)*int64(stride) + int64(left)*4, stride: int64(stride), rows: last - first,
		bytes: (right - left) * 4, send: sendKeyThrough(*addr, pw)}
	return k.run(*keyLatency)
}

// screenshot captures the screen again and writes it to path.
func screenshot(pw []byte, path string) error {
	_, f, err := rfb.Capture(*addr, pw, 10*time.Second)
	if err != nil {
		return err
	}
	if err := pngshot.Write(path, f.Width, f.Height, f.Stride, f.Pix); err != nil {
		return err
	}
	fmt.Printf("vncprobe: the screen is in %s\n", path)
	return nil
}

// untilAnswered retries a deliberately wrong login until the server
// answers it with a refusal, or `within` passes.
func untilAnswered(within time.Duration) error {
	deadline := time.Now().Add(within)
	for {
		_, err := rfb.Probe(*addr, []byte("\x00not-the-password"), 5*time.Second)
		if errors.Is(err, rfb.ErrAuthFailed) {
			return nil
		}
		if err == nil {
			return errors.New("a wrong password was accepted")
		}
		if time.Now().After(deadline) {
			return fmt.Errorf("no answer within %v: %w", within, err)
		}
		time.Sleep(2 * time.Second)
	}
}
