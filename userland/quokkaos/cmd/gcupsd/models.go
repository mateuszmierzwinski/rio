package main

import "io"

// call is what comes with a request besides its attributes.
type call struct {
	document io.Reader // what follows the attributes: the document of a Print-Job
	admin    bool      // the request carried the administrator's word
	host     string    // the address the program used for the service: job and printer addresses are given under it
}
