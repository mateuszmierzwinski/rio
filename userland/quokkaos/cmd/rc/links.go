package main

import (
	"fmt"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rclinks"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
)

// links runs enable, disable, mask and unmask: rc-update's edits under
// rc's old names. Names are checked by rclinks, so none can step out of
// its directory.
func links(root runlevel.Root, command string, args []string) error {
	if len(args) == 0 {
		return fmt.Errorf("%s needs a service name", command)
	}
	name, level := args[0], "default"
	if len(args) > 1 {
		level = args[1]
	}
	l := rclinks.Links{Root: root}
	switch command {
	case "enable":
		return l.Add(name, level)
	case "disable":
		return l.Del(name, level)
	case "mask":
		return l.Mask(name)
	}
	return l.Unmask(name)
}
