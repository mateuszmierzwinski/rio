// lp is the print service's tools in one program: lp, lpstat, lpadmin and
// cancel, by the name it is run under (links of those names point at it),
// as CUPS's users know them. Each speaks IPP to gcupsd on this machine
// (plan E5.7).
package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
)

const (
	serverAddress = "127.0.0.1:631"
	tokenPath     = "/run/gcups/admin" // #nosec G101 -- where the token is kept, not a token
)

// toolsOf gives the tools by the names the program is run under.
func toolsOf(c *client) map[string]tool {
	return map[string]tool{
		"lp": lpTool{c, c}, "lpstat": lpstatTool{c, c}, "lpadmin": lpadminTool{c, c}, "cancel": cancelTool{c, c},
	}
}

func main() {
	server := os.Getenv("GCUPS_SERVER")
	if server == "" {
		server = serverAddress
	}
	tools := toolsOf(&client{server: server, tokenPath: tokenPath})
	name := filepath.Base(os.Args[0])
	chosen, known := tools[name]
	if !known {
		fmt.Fprintf(os.Stderr, "%s: run me as lp, lpstat, lpadmin or cancel\n", name)
		os.Exit(2)
	}
	if err := chosen.Run(os.Args[1:], os.Stdout); err != nil {
		if !errors.Is(err, errUsage) {
			fmt.Fprintf(os.Stderr, "%s: %v\n", name, err)
		}
		os.Exit(1)
	}
}
