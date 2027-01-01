// Package fastboot speaks Android's boot loader protocol as far as asking
// goes: variables, and the commands that change nothing on the device's
// storage (plan K10.4). It does not download, flash or erase.
package fastboot

const (
	commandMax = 64  // the protocol's first version; every boot loader takes it
	answerMax  = 256 // a boot loader's answer packet
	maxInfos   = 1000
	tagBytes   = 4
)

// client is a Client over a Transport.
type client struct {
	link Transport
}

// NewClient gives the boot loader at the other end of link.
func NewClient(link Transport) Client {
	return &client{link: link}
}

// answer takes the device's next packet, parted into its tag and text.
func (c *client) answer() (string, string, error) {
	b, err := c.link.Take(answerMax)
	if err != nil {
		return "", "", err
	}
	return splitAnswer(b)
}

// Command sends a command and reads answers until OKAY or FAIL.
func (c *client) Command(command string) (string, []string, error) {
	if len(command) == 0 || len(command) > commandMax {
		return "", nil, ErrTooLong
	}
	if err := c.link.Send([]byte(command)); err != nil {
		return "", nil, err
	}
	var infos []string
	for len(infos) <= maxInfos {
		tag, text, err := c.answer()
		switch {
		case err != nil:
			return "", infos, err
		case tag == "OKAY":
			return text, infos, nil
		case tag == "FAIL":
			return "", infos, &FailError{Reason: text}
		case tag == "DATA":
			return "", infos, ErrWantsData
		}
		infos = append(infos, text)
	}
	return "", infos, ErrTooMany
}

// Getvar asks for one variable.
func (c *client) Getvar(name string) (string, error) {
	value, _, err := c.Command("getvar:" + name)
	return value, err
}
