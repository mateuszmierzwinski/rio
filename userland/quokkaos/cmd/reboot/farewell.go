package main

import (
	"os"
	"time"
)

const (
	// leavingPath is the file displayd watches (DESKTOP_LEAVING_PATH in
	// userland/ui/protocol/desktop_settings.h): its first word is the action.
	leavingPath = "/run/rio-leaving"
	// displayPidPath is there while the display server runs under its supervisor.
	displayPidPath = "/run/supervise-displayd.pid"
	// farewellPause is how long the screen is given to show the words:
	// displayd looks for the file once a second.
	farewellPause = 1500 * time.Millisecond
)

// screenFarewell tells displayd by a file, and waits for it to be seen only
// when a display server is there to see it.
type screenFarewell struct {
	path, pidPath string
	pause         time.Duration
	sleep         func(time.Duration)
}

// newScreenFarewell returns the desktop over those two paths.
func newScreenFarewell(path, pidPath string, pause time.Duration, sleep func(time.Duration)) desktop {
	return &screenFarewell{path: path, pidPath: pidPath, pause: pause, sleep: sleep}
}

// Farewell writes the action for displayd and gives it time to paint. A
// machine without a desktop, or a file that cannot be written, delays nothing:
// the restart matters more than the words.
func (s *screenFarewell) Farewell(action string) {
	if _, err := os.Stat(s.pidPath); err != nil {
		return
	}
	if err := os.WriteFile(s.path, []byte(action+"\n"), 0o644); err != nil { // #nosec G306 -- displayd's reading; no secret
		return
	}
	s.sleep(s.pause)
}
