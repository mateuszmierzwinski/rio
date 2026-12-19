// SPDX-License-Identifier: MIT

package review

import "errors"

// What is refused, in words the page shows.
var (
	ErrNoDocument  = errors.New("no such document, or not one that can be shown here")
	ErrNoRow       = errors.New("the plan has no such row")
	ErrNoItem      = errors.New("nothing was put up for review there")
	ErrChanged     = errors.New("the text changed while you were reading: look at it again, nothing was recorded")
	ErrNeedsText   = errors.New("say what should change")
	ErrTooLong     = errors.New("the text is longer than 4000 characters")
	ErrNothing     = errors.New("a request needs a document or a question")
	ErrBadDecision = errors.New("a decision is approve, changes or comment")
	ErrBadLog      = errors.New("the review log is damaged")
	ErrBadName     = errors.New("the file needs a plain name ending in .md, .txt, .pdf, .png, .jpg, .csv, .json, .log or .patch")
)
