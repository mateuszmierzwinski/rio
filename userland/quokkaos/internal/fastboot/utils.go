package fastboot

// splitAnswer parts an answer packet into its tag and its text; text that
// is not printable ASCII is made so.
func splitAnswer(b []byte) (string, string, error) {
	if len(b) < tagBytes {
		return "", "", ErrAnswer
	}
	tag := string(b[:tagBytes])
	if tag != "OKAY" && tag != "FAIL" && tag != "INFO" && tag != "DATA" {
		return "", "", ErrAnswer
	}
	text := make([]byte, 0, len(b)-tagBytes)
	for _, c := range b[tagBytes:] {
		if c < 0x20 || c > 0x7e {
			c = '?'
		}
		text = append(text, c)
	}
	return tag, string(text), nil
}
