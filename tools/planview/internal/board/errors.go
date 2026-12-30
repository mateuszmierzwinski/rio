// SPDX-License-Identifier: MIT

package board

import "errors"

// What is refused, in words the page shows.
var (
	ErrNoColumn  = errors.New("the board has no such column")
	ErrNoCard    = errors.New("the plan has no such card")
	ErrNeedsText = errors.New("a card needs a title")
	ErrTooLong   = errors.New("the text is longer than 4000 characters")
	ErrNobody    = errors.New("a change needs to say who makes it")
)
