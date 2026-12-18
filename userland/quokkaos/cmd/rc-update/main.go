// rc-update — adds services to runlevels and removes them (symlinks only;
// init need not be running): rc-update add sshd default.
package main

import (
	"flag"
	"fmt"
	"os"
	"sort"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rclinks"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/rctools"
)

var etc = flag.String("etc", "/etc", "where init.d and runlevels live")

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s add|del <service> [runlevel…] | show [runlevel]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Adds services to runlevels (default: default) or removes them.\n\nOptions:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	links := rclinks.Links{Root: rctools.Env{Etc: *etc}.Root()}
	args := flag.Args()
	if len(args) == 0 || args[0] == "show" {
		show(links, args)
		return
	}
	if len(args) < 2 || args[0] != "add" && args[0] != "del" && args[0] != "delete" {
		flag.Usage()
		os.Exit(1)
	}
	os.Exit(edit(links, args[0], args[1], levelsOf(args[2:])))
}

// levelsOf is the runlevels named, default when none.
func levelsOf(args []string) []string {
	if len(args) == 0 {
		return []string{"default"}
	}
	return args
}

// edit adds or removes a service in each level.
func edit(links rclinks.Links, verb, name string, levels []string) int {
	status := 0
	for _, level := range levels {
		var err error
		if verb == "add" {
			err = links.Add(name, level)
		} else {
			err = links.Del(name, level)
		}
		if err != nil {
			fmt.Fprintf(os.Stderr, " * rc-update: %v\n", err)
			status = 1
			continue
		}
		fmt.Printf(" * service %s %s runlevel %s\n", name, verbText(verb), level)
	}
	return status
}

// show prints each service and its runlevels, or one level's services.
func show(links rclinks.Links, args []string) {
	shown := links.Show(osfs.Files{})
	names := make([]string, 0, len(shown))
	for n := range shown {
		names = append(names, n)
	}
	sort.Strings(names)
	for _, n := range names {
		if len(args) > 1 && !contains(shown[n], args[1]) {
			continue
		}
		fmt.Printf(" %20s | %s\n", n, strings.Join(shown[n], " "))
	}
}

// contains reports whether list holds s.
func contains(list []string, s string) bool {
	for _, v := range list {
		if v == s {
			return true
		}
	}
	return false
}

// verbText is what an edit did, in OpenRC's words.
func verbText(verb string) string {
	if verb == "add" {
		return "added to"
	}
	return "removed from"
}
