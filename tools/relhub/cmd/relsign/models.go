// SPDX-License-Identifier: MIT

package main

import "mattmierzwinski.com/rio/tools/relhub/internal/publisher"

// releaseOptions are the flags sign and publish share.
type releaseOptions struct {
	key     *string
	request publisher.Request
}
