package regress

import (
	"context"
	"strings"
)

// NanoG's keys (internal/nanog/keys.go in QuokkaOS): ^O writes, ^X exits.
const (
	keyWriteOut = "\x0f"
	keyExit     = "\x18"
	keyEnter    = "\r"
)

// nanogCheck: NanoG opens a new file, takes an edit, saves it, and reads it
// back on a second open (plan B6.3). It works in one file of its own under
// /tmp, removed before and after.
type nanogCheck struct {
	board Board
	path  string // the file the check edits
	token string // the line typed, unique to the run
}

func (c *nanogCheck) Name() string { return "nanog open, edit, save, reopen" }

// Run performs the four stages, stopping at the first that fails.
func (c *nanogCheck) Run(ctx context.Context) Result {
	defer func() { _, _ = c.board.Run(ctx, "rm -f "+c.path) }()
	stages := []func(context.Context) string{c.removeOld, c.editAndSave, c.checkBytes, c.reopen}
	for _, stage := range stages {
		if problem := stage(ctx); problem != "" {
			return fail(c.Name(), problem)
		}
	}
	return pass(c.Name(), c.path+": written, read back, reopened")
}

// removeOld clears any file left by an interrupted run.
func (c *nanogCheck) removeOld(ctx context.Context) string {
	if out, err := c.board.Run(ctx, "rm -f "+c.path); err != nil || out.ExitCode != 0 {
		return "could not clear " + c.path
	}
	return ""
}

// editAndSave types the token into a new file, writes it out and exits.
func (c *nanogCheck) editAndSave(ctx context.Context) string {
	steps := []TerminalStep{
		{WaitFor: "New file"},
		{Send: c.token, WaitFor: c.token},
		{Send: keyWriteOut, WaitFor: "File Name to Write"},
		{Send: keyEnter, WaitFor: "Wrote 1 lines"},
		{Send: keyExit},
	}
	return c.onTerminal(ctx, "edit", steps)
}

// checkBytes reads the saved file with cat: exactly the token and a newline.
func (c *nanogCheck) checkBytes(ctx context.Context) string {
	out, err := c.board.Run(ctx, "cat "+c.path)
	if err != nil {
		return "cat: " + err.Error()
	}
	if out.Stdout != c.token+"\n" {
		return "saved file holds " + Truncate(strings.TrimSpace(out.Stdout), detailLimit) + ", want " + c.token
	}
	return ""
}

// reopen opens the file again: NanoG must show the token and say it read one
// line. Both are drawn in one frame, so the step waits for the token and the
// status is checked in the transcript (a second wait would start after it).
func (c *nanogCheck) reopen(ctx context.Context) string {
	steps := []TerminalStep{{WaitFor: c.token}, {Send: keyExit}}
	screen, err := c.board.RunTerminal(ctx, "nanog "+c.path, steps)
	if err != nil {
		return "reopen: " + err.Error() + "; screen: " + Truncate(StripTerminal(screen), detailLimit)
	}
	if !strings.Contains(StripTerminal(screen), "Read 1 lines") {
		return "reopen: no \"Read 1 lines\"; screen: " + Truncate(StripTerminal(screen), detailLimit)
	}
	return ""
}

// onTerminal runs nanog on the check's file with steps; "" on success.
func (c *nanogCheck) onTerminal(ctx context.Context, stage string, steps []TerminalStep) string {
	screen, err := c.board.RunTerminal(ctx, "nanog "+c.path, steps)
	if err != nil {
		return stage + ": " + err.Error() + "; screen: " + Truncate(StripTerminal(screen), detailLimit)
	}
	return ""
}
