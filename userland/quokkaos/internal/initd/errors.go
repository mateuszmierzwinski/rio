package initd

import "fmt"

// UnknownServiceError is a request naming something that is not a service.
//
// Typed because rc distinguishes it: a name that does not exist is a typo to
// report, where a service that exists and failed is a state to display.
type UnknownServiceError struct {
	Name string
}

func (e *UnknownServiceError) Error() string {
	return fmt.Sprintf("%s: no such service", e.Name)
}
