package debugger

// Config is how a Session talks to the debugger.
type Config struct {
	// BreakIn is the sequence that stops the kernel (minikern.kdlbreak).
	BreakIn []byte
}

// Entry is what the debugger says when it stops the machine.
type Entry struct {
	// AlreadyThere: the board was at the prompt before anything was sent.
	AlreadyThere bool     `json:"already_there"`
	Reason       string   `json:"reason"`
	Records      []Record `json:"records"`
}

// Field is one key=value of a record.
type Field struct {
	Key   string `json:"key"`
	Value string `json:"value"`
}

// Record is one line of an answer: an optional name, then its fields in order.
type Record struct {
	Name   string  `json:"name,omitempty"`
	Fields []Field `json:"fields"`
	// Line is the line as it came, with unprintable bytes replaced.
	Line string `json:"line"`
}

// Get returns the first field called key, and whether there is one.
func (r Record) Get(key string) (string, bool) {
	for _, f := range r.Fields {
		if f.Key == key {
			return f.Value, true
		}
	}
	return "", false
}

// Answer is one command and everything it printed.
type Answer struct {
	Command string   `json:"command"`
	RC      int      `json:"rc"`
	Records []Record `json:"records"`
}

// Dump is the standard dump.
type Dump struct {
	Entry   Entry    `json:"entry"`
	Answers []Answer `json:"answers"`
}
