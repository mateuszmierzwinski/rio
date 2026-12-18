package api

import "errors"

// The panel's own refusals.
var (
	ErrUnauthenticated = errors.New("sign in first")
	ErrForbidden       = errors.New("administrators only")
	ErrCSRF            = errors.New("request refused: missing X-FSSD header or cross-site origin")
	ErrBadJSON         = errors.New("the request body is not the expected JSON")
	ErrBadRange        = errors.New("Content-Range must be \"bytes start-end/size\"")
	ErrNotFound        = errors.New("not found")
	ErrSignIn          = errors.New("wrong user name or password")
	ErrInternal        = errors.New("internal error")
	ErrTooLarge        = errors.New("the request body is too large")
)
