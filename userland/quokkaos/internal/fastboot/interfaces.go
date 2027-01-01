package fastboot

// Transport moves bytes to and from the boot loader's bulk endpoints.
type Transport interface {
	Send(data []byte) error
	Take(max int) ([]byte, error)
}

// Client speaks to a boot loader.
type Client interface {
	// Command sends a command and gives the final answer's text and the INFO lines before it.
	Command(command string) (string, []string, error)
	// Getvar asks for one variable.
	Getvar(name string) (string, error)
}
