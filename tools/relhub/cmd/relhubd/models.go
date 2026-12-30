// SPDX-License-Identifier: MIT

package main

import "mattmierzwinski.com/rio/tools/relhub/internal/api"

// settings is what the flags said, as plain values (Rule 21.3).
type settings struct {
	addr    string
	data    string
	keys    string
	allow   string
	maxSize int64
	limits  api.Limits
}
