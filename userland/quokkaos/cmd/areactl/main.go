// areactl loads the named shared areas' policy into the kernel (plan X1.4,
// docs/kernel/shared-areas.md §4): every entry of /etc/rio/areas.d/*.conf,
// each member measured from its program as installed, written to
// /dev/area-policy a line at a time. Run at boot by the `areas` service,
// before the servers, and again after an installation.
package main

import (
	"flag"
	"fmt"
	"os"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/areafiles"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/areas"
)

var (
	dir    = flag.String("dir", "/etc/rio/areas.d", "the directory of *.conf entries")
	policy = flag.String("policy", "/dev/area-policy", "the kernel's policy device")
)

func init() {
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: %s [options]\n\n", os.Args[0])
		fmt.Fprintf(os.Stderr, "Loads the named shared areas' entries into the kernel, members measured.\n\n")
		fmt.Fprintf(os.Stderr, "Options:\n")
		flag.PrintDefaults()
	}
}

func main() {
	flag.Parse()
	if flag.NArg() != 0 {
		flag.Usage()
		os.Exit(1)
	}
	loader := areas.NewLoader(areafiles.NewDir(*dir), areafiles.NewHasher(), areafiles.NewPolicy(*policy))
	r, err := loader.Load()
	if err != nil {
		fmt.Fprintf(os.Stderr, "areactl: %v\n", err)
		os.Exit(1)
	}
	for _, p := range r.Problems {
		fmt.Fprintf(os.Stderr, "areactl: %s:%d: %v\n", p.File, p.Number, p.Err)
	}
	fmt.Printf("areactl: %d entries loaded, %d refused\n", r.Loaded, len(r.Problems))
	if len(r.Problems) != 0 {
		os.Exit(1)
	}
}
