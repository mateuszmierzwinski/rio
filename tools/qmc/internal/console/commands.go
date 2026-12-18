package console

import (
	"mattmierzwinski.com/rio/lib/go/termkit/term"
	"mattmierzwinski.com/rio/lib/go/termkit/ui"
)

// What the console can be asked to do, and the two tables that ask: the
// menus and the function keys. Both name the same commands, so a key and a
// menu item cannot drift into doing different things.

// commands is the table, built once per console (Rule 6.1).
func commands() map[string]command {
	return map[string]command{
		commandRefresh: refreshCommand{},
		commandAddress: addressCommand{},
		commandPause:   pauseCommand{},
		commandAbout:   aboutCommand{},
		commandQuit:    quitCommand{},
		commandMenu:    menuCommand{},
	}
}

// keyCommands is which command each function key runs. They are Lazurite's
// keys adapted to a console that has no files: F2 is this program's
// "refresh" where it is Lazurite's "save", because both are the key you
// press without looking.
var keyCommands = map[term.KeyCode]string{
	term.KeyF1:  commandAbout,
	term.KeyF2:  commandRefresh,
	term.KeyF3:  commandAddress,
	term.KeyF5:  commandPause,
	term.KeyF10: commandMenu,
}

// menus is the menu bar.
func menus() []ui.Menu {
	return []ui.Menu{
		{Title: "~B~oard", Items: []ui.Item{
			{Label: "~R~efresh now", Keys: "F2", Command: commandRefresh},
			{Label: "~A~ddress…", Keys: "F3", Command: commandAddress},
			{Label: "~P~ause refresh", Keys: "F5", Command: commandPause},
			{},
			{Label: "e~X~it", Keys: "Alt+X", Command: commandQuit},
		}},
		{Title: "~H~elp", Items: []ui.Item{
			{Label: "~A~bout", Keys: "F1", Command: commandAbout},
		}},
	}
}

// refreshCommand asks the board now. It clears the wait as well as
// starting an attempt: an operator pressing F2 while the console is
// backing off means "try now", not "try after the countdown".
type refreshCommand struct{}

func (refreshCommand) run(a *app) {
	a.link.next = a.deps.Clock.Now()
	a.Refresh()
}

// addressCommand asks which board to watch.
type addressCommand struct{}

func (addressCommand) run(a *app) {
	prompt := ui.NewPrompt("Board address", "host:port of the board's qmcd", a.address)
	a.dialog, a.prompt, a.dialogAt = prompt, prompt, commandAddress
}

// pauseCommand stops and restarts the automatic refresh. A paused console
// still refreshes on F2 — pausing is about not touching the board, not
// about not being able to.
type pauseCommand struct{}

func (pauseCommand) run(a *app) {
	a.paused = !a.paused
	a.status = "refresh paused — F2 reads once, F5 resumes"
	if !a.paused {
		a.status = "refresh resumed"
		a.link.next = a.deps.Clock.Now()
	}
}

// aboutCommand says what this program is.
type aboutCommand struct{}

func (aboutCommand) run(a *app) {
	a.dialog, a.dialogAt = ui.NewMessage(a.deps.Brand, aboutLines(a)), commandAbout
}

// quitCommand leaves.
type quitCommand struct{}

func (quitCommand) run(a *app) { a.quit = true }

// menuCommand gives the keyboard to the menu bar, which is what F10 does
// in every program this one is modelled on.
type menuCommand struct{}

func (menuCommand) run(a *app) { a.menu.Enter() }
