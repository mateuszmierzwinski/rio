// SPDX-License-Identifier: MIT

package main

import "errors"

// errUsage: the command line is not one relsign understands. It is answered
// with the usage text.
var errUsage = errors.New("usage")
