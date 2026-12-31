/* The Bluetooth service's status read (btstatus.h): what the service
 * writes, a search going on, and the bounds. The sheet's own test
 * (displayd's btsheet_test) reads the same lines with worse in them. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "btstatus.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

int main(void) {
    struct btstatus s;
    char many[40u * 48u] = "present 1\nenabled 1\n";
    CHECK(btstatus_parse("present 1\nenabled 1\nsearching 1\naddress 00:11:22:33:44:55\nnote Looking\n"
                         "device a1:b2:c3:d4:e5:f6 1 962 -55 3 A mouse\n", &s));
    CHECK(s.present && s.enabled && s.searching && strcmp(s.address, "00:11:22:33:44:55") == 0 && strcmp(s.note, "Looking") == 0);
    CHECK(s.count == 1 && s.device[0].connected && s.device[0].paired && strcmp(s.device[0].name, "A mouse") == 0);
    CHECK(btstatus_parse("present 1\nsearching 0\n", &s) && !s.searching);
    CHECK(btstatus_parse("present 1\nsearching 11\nsearching yes\n", &s) && !s.searching);
    CHECK(!btstatus_parse(NULL, &s) && !s.present && !s.searching && s.count == 0);
    for (unsigned i = 0; i < 40u; i++) {
        sprintf(many + strlen(many), "device a1:b2:c3:d4:e5:%02x 0 0 -50 0 device %u\n", i, i);
    }
    CHECK(btstatus_parse(many, &s) && s.count == BTSTATUS_DEVICES && strcmp(s.device[15].name, "device 15") == 0);
    {
        char dir[] = "/tmp/btstatus_test.XXXXXX", path[64], got[32] = "";
        FILE *f;
        CHECK(mkdtemp(dir) != NULL && btstatus_tell(dir, 's', 7, "search\n"));
        snprintf(path, sizeof path, "%s/s00000007", dir);
        f = fopen(path, "r");
        CHECK(f != NULL && fgets(got, sizeof got, f) != NULL && strcmp(got, "search\n") == 0);
        if (f != NULL) {
            fclose(f);
        }
        (void)remove(path);
        (void)remove(dir);
        CHECK(!btstatus_tell("/nonexistent/dir", 's', 1, "search\n"));
    }
    if (failures != 0) {
        printf("btstatus_test: %d FAILED\n", failures);
        return 1;
    }
    printf("btstatus_test: ok\n");
    return 0;
}
