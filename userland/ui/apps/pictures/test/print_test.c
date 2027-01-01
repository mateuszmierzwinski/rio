/* print: the tool run on a file, and what comes of it kept as one line. The
 * tools here are the system's own small ones, never a printer's. */
#include "print.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    char said[PRINT_SAID];
    assert(print_file("/bin/true", "a.png", said) && strcmp(said, "Sent to the printer.") == 0);
    assert(!print_file("/bin/false", "a.png", said) && strcmp(said, "Printing failed.") == 0);
    assert(!print_file("/bin/ls", "/no/such/picture.png", said) && strstr(said, "/no/such/picture.png") != NULL);
    assert(strchr(said, '\n') == NULL);
    assert(!print_file("/no/such/tool", "a.png", said) && strcmp(said, "The print tool is not installed.") == 0);
    puts("print: ok");
    return 0;
}
