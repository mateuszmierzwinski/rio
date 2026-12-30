// SPDX-License-Identifier: MIT

package main

import "errors"

// errRequired: a flag the hub cannot start without is missing.
var errRequired = errors.New("-data and -keys are required, and -max-size must be positive")
