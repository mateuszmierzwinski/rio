package fbdev

// geometry is what the two FBIOGET ioctls say about the device.
type geometry struct {
	width, height, bpp     int
	redAt, greenAt, blueAt int // each channel's bit offset
	stride, length         int // bytes a line, bytes in all
}
