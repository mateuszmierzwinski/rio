// rc-status — shows services and their states by runlevel. It asks init;
// when init does not answer it reads the state directory and the
// runlevel links itself.
package main

import (
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rclinks"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rcstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rctools"
)

var (
	etc   = flag.String("etc", "/etc", "where init.d and runlevels live")
	state = flag.String("state", "/run/openrc", "the service state directory")
	sock  = flag.String("socket", control.SocketPath, "init's control socket")
	level = flag.String("level", "", "show only this runlevel")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [-level runlevel]\n\nShows services and their states.\n\nOptions:\n", os.Args[0])
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	statuses := fromInit()
	if statuses == nil {
		statuses = fromDisk()
	}
	var shown []control.Status
	for _, st := range statuses {
		if *level == "" || st.Runlevel == *level {
			shown = append(shown, st)
		}
	}
	rctools.PrintStatuses(os.Stdout, shown)
}

// fromInit is init's list, nil when init does not answer.
func fromInit() []control.Status {
	resp, err := control.Ask(*sock, control.Request{Op: control.OpList})
	if err != nil || resp.Error != "" {
		return nil
	}
	return resp.Services
}

// fromDisk builds the list from the runlevel links and the state directory.
func fromDisk() []control.Status {
	e := rctools.Env{Etc: *etc}
	files := osfs.Files{}
	levels := rclinks.Links{Root: e.Root()}.Show(files)
	states := rcstate.Dir{Path: *state}
	var out []control.Status
	for _, name := range e.Services(files) {
		lv := "-"
		if l := levels[name]; len(l) > 0 {
			lv = l[len(l)-1]
		}
		out = append(out, control.Status{Name: name, Runlevel: lv, State: string(states.StateOf(name))})
	}
	return out
}
