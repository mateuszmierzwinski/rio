// SPDX-License-Identifier: MIT

package api

import "errors"

var (
	// ErrForm means the publish request is not the multipart form the hub reads.
	ErrForm = errors.New("api: the publish form is malformed")
	// ErrFieldTooLong means a text field of the form is longer than any valid value.
	ErrFieldTooLong = errors.New("api: a field of the publish form is too long")
	// ErrNoArtifact means the form ended before its artifact part.
	ErrNoArtifact = errors.New("api: the publish form has no artifact part after its fields")
	// ErrUpload means the artifact stopped arriving.
	ErrUpload = errors.New("api: the upload was not received completely")
	// ErrUnauthorized means no token, or not the token.
	ErrUnauthorized = errors.New("api: a valid publish token is required")
	// ErrPublishDisabled means the hub was started without a publish token.
	ErrPublishDisabled = errors.New("api: publishing is disabled on this hub")
	// ErrWeakToken means a publish token shorter than 16 bytes is refused at start.
	ErrWeakToken = errors.New("api: the publish token must be at least 16 bytes")
	// ErrAllow means -allow is not a list of networks.
	ErrAllow = errors.New("api: the allowed networks must be CIDRs separated by commas")
	// errInternal is what a caller is told when the reason is the hub's own.
	errInternal = errors.New("api: the hub could not do that")
)
