package raster

import "errors"

// What a page that cannot be written is refused with.
var (
	ErrNoSize      = errors.New("raster: a page with no width, height or resolution")
	ErrTooManyRows = errors.New("raster: more pages written than were said")
	ErrNoPicture   = errors.New("raster: a picture with no size")
)
