package main

import (
	"bufio"
	"errors"
	"fmt"
	"net"
	"os"
	"text/tabwriter"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
)

// ask sends one request to init and prints the answer.
//
// A short dial timeout, and a message that says what to do: "init is not
// listening" is actionable where a bare connection-refused is not, and on a
// machine whose init did not come up this is the error an operator will see
// first.
func ask(req control.Request) error {
	conn, err := net.DialTimeout("unix", *sock, 2*time.Second)
	if err != nil {
		return fmt.Errorf("init is not listening on %s (%w); enable and disable still work",
			*sock, err)
	}
	defer func() { _ = conn.Close() }()
	if err := control.Encode(conn, req); err != nil {
		return err
	}
	resp, err := control.DecodeResponse(bufio.NewReader(conn))
	if err != nil {
		return err
	}
	if resp.Error != "" {
		return errors.New(resp.Error)
	}
	if len(resp.Services) > 0 {
		print(resp.Services)
	}
	return nil
}

// print writes the status table.
//
// Through a tabwriter so the columns line up whatever the service names are:
// a status table that does not align is one an operator reads wrongly, and
// the ready column being mistaken for the state column is a real way to
// misread a boot.
func print(services []control.Status) {
	w := tabwriter.NewWriter(os.Stdout, 0, 0, 2, ' ', 0)
	// The tabwriter buffers: a write to it cannot fail; Flush meets stdout.
	_, _ = fmt.Fprintln(w, "SERVICE\tRUNLEVEL\tSTATE\tPID\tREADY\tRESTARTS\tLAST EXIT\tDETAIL")
	for _, s := range services {
		_, _ = fmt.Fprintf(w, "%s\t%s\t%s\t%s\t%v\t%d\t%d\t%s\n", s.Name, dash(s.Runlevel), s.State,
			pid(s.PID), s.Ready, s.Restarts, s.LastExit, s.Detail)
	}
	_ = w.Flush()
}

func dash(s string) string {
	if s == "" {
		return "-"
	}
	return s
}

// pid prints a dash rather than zero for a service that is not running,
// because a PID of 0 reads as a real process id.
func pid(p int) string {
	if p == 0 {
		return "-"
	}
	return fmt.Sprintf("%d", p)
}
