package debugger

import (
	"context"
	"errors"
	"strings"
)

// driverCommands is the prefix of the GPU driver's commands, all of which
// belong in a dump (plan K3, "Reserved for Track C").
const driverCommands = "pvr_"

// standardCommands is what is asked of every stopped machine, the most
// telling first, in case it does not survive the rest.
var standardCommands = []string{
	"bt", "bt hart 1", "bt hart 2", "bt hart 3", "bt hart 4",
	"threads", "procs", "irqs", "timers", "dmesg 400",
}

// Dump enters and runs the standard commands, then the driver's that take no
// argument. An error after the first answer is joined to what was collected.
func (s *session) Dump(ctx context.Context) (Dump, error) {
	entry, err := s.Enter(ctx)
	if err != nil {
		return Dump{}, err
	}
	dump := Dump{Entry: entry}
	help, err := s.Run(ctx, "help")
	if err != nil {
		return dump, err
	}
	var failures []error
	for _, command := range append(standardCommands[:len(standardCommands):len(standardCommands)], driverDumps(help)...) {
		answer, err := s.Run(ctx, command)
		if err != nil {
			failures = append(failures, err)
			continue
		}
		dump.Answers = append(dump.Answers, answer)
	}
	return dump, errors.Join(failures...)
}

// driverDumps lists the driver's commands in an answer to help, without those
// whose help says they take an argument (`<`).
func driverDumps(help Answer) []string {
	var names []string
	for _, r := range help.Records {
		name, _ := r.Get("name")
		text, _ := r.Get("help")
		if strings.HasPrefix(name, driverCommands) && !strings.Contains(text, "<") {
			names = append(names, name)
		}
	}
	return names
}
