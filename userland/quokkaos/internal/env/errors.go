package env

import "fmt"

// UndefinedError is a ${VAR} naming something not yet defined.
//
// Deliberately an error rather than an empty expansion: a service that
// starts with an empty value where a path belonged fails later and
// elsewhere, and the connection back to the typo is lost.
type UndefinedError struct {
	Name string
}

func (e *UndefinedError) Error() string {
	return fmt.Sprintf("${%s} is not defined at this point; only keys already merged may be referenced", e.Name)
}

// UnterminatedError is a ${ with no closing brace.
type UnterminatedError struct {
	Value string
}

func (e *UnterminatedError) Error() string {
	return fmt.Sprintf("%q has a ${ that is never closed", e.Value)
}

// BadNameError is a variable name execve could not carry.
type BadNameError struct {
	Name string
	Why  string
}

func (e *BadNameError) Error() string {
	return fmt.Sprintf("environment name %q is %s", e.Name, e.Why)
}
