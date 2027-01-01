/* printersconf: the printers' file read, names and typed addresses judged. */
#include "printersconf.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_the_file_is_read_and_its_bad_lines_left_out(void) {
    const char *text = "# RIO's printers\n"
                       "default=desk\n"
                       "printer=desk everywhere ipp://192.0.2.7/ipp/print\n"
                       "printer=../etc everywhere ipp://x/\n"
                       "printer=short\n"
                       "noise\n"
                       "printer=attic raw http://attic.example:631/\n";
    struct printersconf conf = printersconf_parse(text, strlen(text));
    assert(conf.printers == 2 && strcmp(conf.chosen, "desk") == 0);
    assert(strcmp(conf.printer[0].name, "desk") == 0 && strcmp(conf.printer[0].driver, "everywhere") == 0);
    assert(strcmp(conf.printer[0].address, "ipp://192.0.2.7/ipp/print") == 0);
    assert(strcmp(conf.printer[1].name, "attic") == 0 && strcmp(conf.printer[1].driver, "raw") == 0);
    conf = printersconf_parse("", 0);
    assert(conf.printers == 0 && conf.chosen[0] == '\0');
}

static void test_no_more_printers_than_there_is_room_for(void) {
    char text[4096] = "";
    struct printersconf conf;
    for (int i = 0; i < 30; i++) {
        char line[64];
        snprintf(line, sizeof line, "printer=p%d everywhere ipp://h/\n", i);
        strcat(text, line);
    }
    conf = printersconf_parse(text, strlen(text));
    assert(conf.printers == PRINTERS_MOST);
}

static void test_names(void) {
    assert(printersconf_name_ok("desk") && printersconf_name_ok("Canon_TS5100-2"));
    assert(!printersconf_name_ok("") && !printersconf_name_ok("a b") && !printersconf_name_ok("a/b") && !printersconf_name_ok("p;rm"));
}

static void test_a_typed_address_is_made_whole(void) {
    char out[PRINTER_ADDRESS];
    char longer[PRINTER_ADDRESS + 8];
    assert(printersconf_address("192.0.2.7", out) && strcmp(out, "ipp://192.0.2.7/ipp/print") == 0);
    assert(printersconf_address("printer.local", out) && strcmp(out, "ipp://printer.local/ipp/print") == 0);
    assert(printersconf_address("ipp://p:631/printers/x", out) && strcmp(out, "ipp://p:631/printers/x") == 0);
    assert(printersconf_address("http://p/ipp", out) && strcmp(out, "http://p/ipp") == 0);
    assert(!printersconf_address("", out) && !printersconf_address("a b", out) && !printersconf_address("p\n", out));
    assert(!printersconf_address("file:///etc/passwd", out) && !printersconf_address("ipps://p/", out));
    memset(longer, 'a', sizeof longer - 1);
    longer[sizeof longer - 1] = '\0';
    assert(!printersconf_address(longer, out));
}

int main(void) {
    test_the_file_is_read_and_its_bad_lines_left_out();
    test_no_more_printers_than_there_is_room_for();
    test_names();
    test_a_typed_address_is_made_whole();
    puts("printersconf: ok");
    return 0;
}
