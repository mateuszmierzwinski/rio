package main

import (
	"context"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/ipp"
)

// operation answers one kind of IPP request.
type operation interface {
	// Serve answers the request; `call` says who asks and carries the document.
	Serve(ctx context.Context, request ipp.Message, call call) ipp.Message
}

// tokenSource gives the word that shows a request comes from the machine's administrator.
type tokenSource interface {
	Token() string
}
