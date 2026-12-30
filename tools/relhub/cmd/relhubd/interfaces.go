// SPDX-License-Identifier: MIT

package main

// notice is where start-up lines go; *log.Logger is one.
type notice interface {
	Printf(format string, arguments ...any)
}
