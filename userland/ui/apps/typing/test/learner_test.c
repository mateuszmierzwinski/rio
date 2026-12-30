/* learner: what is a name and what is not, and writing one key by key. */
#include "learner.h"

#include <string.h>

#include "check.h"

static void test_names(void) {
    CHECK(learner_name_ok("Learner") && learner_name_ok("a") && learner_name_ok("Ada99") && learner_name_ok("0123456789abcdef"));
    CHECK(learner_name_ok(LEARNER_DEFAULT));
}

static void test_what_is_no_name(void) {
    CHECK(!learner_name_ok(NULL) && !learner_name_ok("") && !learner_name_ok("0123456789abcdefg"));
    CHECK(!learner_name_ok("a b") && !learner_name_ok("a/b") && !learner_name_ok("..") && !learner_name_ok("."));
    CHECK(!learner_name_ok("../etc") && !learner_name_ok("a\nb") && !learner_name_ok("a-b") && !learner_name_ok("a_b"));
    CHECK(!learner_name_ok("caf\xc3\xa9") && !learner_name_ok("a\\b") && !learner_name_ok("~") && !learner_name_ok("a.b"));
}

static void test_writing_a_name(void) {
    char name[LEARNER_NAME_ROOM] = "";
    CHECK(learner_name_type(name, 'A') && learner_name_type(name, 'd') && learner_name_type(name, '4'));
    CHECK(strcmp(name, "Ad4") == 0 && learner_name_erase(name) && strcmp(name, "Ad") == 0);
}

static void test_writing_what_may_not_stand_in_a_name(void) {
    char name[LEARNER_NAME_ROOM] = "Ad";
    CHECK(!learner_name_type(name, '/') && !learner_name_type(name, ' ') && !learner_name_type(name, '.'));
    CHECK(!learner_name_type(name, '\0') && strcmp(name, "Ad") == 0);
    strcpy(name, "0123456789abcdef");
    CHECK(!learner_name_type(name, 'x') && strlen(name) == LEARNER_NAME_MAX);
    name[0] = '\0';
    CHECK(!learner_name_erase(name) && name[0] == '\0');
}

int main(void) {
    RUN(test_names);
    RUN(test_what_is_no_name);
    RUN(test_writing_a_name);
    RUN(test_writing_what_may_not_stand_in_a_name);
    return check_failures != 0;
}
