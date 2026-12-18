package rawterm

// Options is how Open sets the terminal up.
type Options struct {
	// AltScreen switches to the alternate screen, so the shell's screen and
	// scrollback come back unchanged at Restore (nanog, less). Without it
	// the program draws into the scrollback, as more does.
	AltScreen bool
}
