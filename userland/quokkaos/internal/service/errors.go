package service

import "fmt"

// BadValueError is a value that cannot mean what it says.
type BadValueError struct {
	Key   string
	Value string
	Why   string
}

func (e *BadValueError) Error() string {
	return fmt.Sprintf("%s = %q is %s", e.Key, e.Value, e.Why)
}
