package sed

// cmdParser reads one command's arguments, after its letter.
type cmdParser interface {
	// addrLimit is how many addresses the command takes, and what GNU
	// says when it takes none and was given some.
	addrLimit() (int, string)
	parse(p *parser, c *command) error
}

// sFlagParser reads one of the s command's flags, its letter already read.
type sFlagParser interface {
	apply(p *parser, s *substitution, flag byte) error
}

// cmdExecutor runs one command on the machine.
type cmdExecutor interface {
	exec(m *machine, c *command) action
}
