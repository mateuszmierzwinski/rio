// SPDX-License-Identifier: MIT
//
// The ladder's one-line JSON result (harness.h, plan A7.10).
#include "harness.h"

// json_string writes s as a JSON string literal: quote, backslash and every
// byte below 0x20 escaped, so a device name cannot break the line.
static int json_string(FILE *out, const char *s)
{
	if (fputc('"', out) == EOF)
		return -1;
	for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
		int rc;

		if (*p == '"' || *p == '\\')
			rc = fprintf(out, "\\%c", *p);
		else if (*p < 0x20)
			rc = fprintf(out, "\\u%04x", *p);
		else
			rc = fputc(*p, out) == EOF ? -1 : 1;
		if (rc < 0)
			return -1;
	}
	return fputc('"', out) == EOF ? -1 : 0;
}

int gh_result_write(FILE *out, const struct gh_result *r)
{
	char sum[17];
	int rc = 0;

	gh_checksum_hex(r->checksum, sum);
	rc |= fputs("{\"test\":", out) < 0 ? -1 : json_string(out, r->test);
	rc |= fprintf(out, ",\"pass\":%s,\"skipped\":%s,\"checksum\":\"%s\",\"ms\":%.3f,\"device\":",
		      r->pass ? "true" : "false", r->skipped ? "true" : "false", sum, r->ms) < 0 ? -1 : 0;
	rc |= json_string(out, r->device);
	rc |= fputs(",\"detail\":", out) < 0 ? -1 : json_string(out, r->detail);
	rc |= fputs("}\n", out) < 0 ? -1 : 0;
	return rc ? -1 : (fflush(out) == 0 ? 0 : -1);
}
