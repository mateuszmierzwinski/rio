# embed.awk — od's -tx4 words of a SPIR-V module -> a C header (spirv.bzl).
# Input: lines of 32-bit hex words. Output: a static array and its byte size.
BEGIN {
	print "/* Generated from GLSL by //tests/gpu/shaders (spirv.bzl). Do not edit. */"
	print "#include <stddef.h>"
	print "#include <stdint.h>"
	printf "static const uint32_t %s_spv[] = {\n", sym
	n = 0
}
{
	for (i = 1; i <= NF; i++) {
		printf "%s0x%s", (n % 6 == 0 ? (n ? ",\n\t" : "\t") : ", "), $i
		n++
	}
}
END {
	print "\n};"
	printf "static const size_t %s_spv_size = %d;\n", sym, n * 4
}
