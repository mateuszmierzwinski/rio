/* diskcmd: a partitioning tool's commands read, and what is not one refused. */
#include "core/diskcmd.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static struct diskcmd cmd;

static int parse(const char *text) {
    return diskcmd_parse(text, (uint32_t)strlen(text), &cmd);
}

static void test_a_table_over_the_whole_disk(void) {
    KTEST_CHECK(parse("table sda gpt\n") == KERR_OK);
    KTEST_CHECK(cmd.verb == DISKCMD_TABLE && strcmp(cmd.target, "sda") == 0);
    KTEST_CHECK(cmd.table.kind == PARTITION_TABLE_GPT && cmd.table.count == 0u);
    KTEST_CHECK(parse("table mmcblk1 dos") == KERR_OK && cmd.table.kind == PARTITION_TABLE_DOS);
}

static void test_a_table_of_named_partitions(void) {
    KTEST_CHECK(parse("table sda dos 2048+1000000:x 1002048+59000000:f\n") == KERR_OK);
    KTEST_CHECK(cmd.table.count == 2u);
    KTEST_CHECK(cmd.table.part[0].first == 2048u && cmd.table.part[0].sectors == 1000000u &&
                !cmd.table.part[0].fat && cmd.table.part[0].present);
    KTEST_CHECK(cmd.table.part[1].first == 1002048u && cmd.table.part[1].fat);
}

static void test_the_table_taken_off(void) {
    KTEST_CHECK(parse("table sda none") == KERR_OK && cmd.table.kind == PARTITION_TABLE_NONE);
    KTEST_CHECK(parse("table sda none 2048+10:x") == KERR_INVAL);
}

static void test_tables_that_are_not(void) {
    KTEST_CHECK(parse("table sda") == KERR_INVAL);
    KTEST_CHECK(parse("table sda ext") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt 2048") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt 2048+10") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt 2048+10:q") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt +10:x") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt 2048+10:xx") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt 99999999999999999999999+10:x") == KERR_INVAL);
    KTEST_CHECK(parse("table sda gpt 1+1:x 3+1:x 5+1:x 7+1:x 9+1:x") == KERR_INVAL);
    KTEST_CHECK(parse("table averyveryverylongdiskname gpt") == KERR_INVAL);
}

static void test_a_format(void) {
    KTEST_CHECK(parse("format sda1 xfs RIODATA\n") == KERR_OK);
    KTEST_CHECK(cmd.verb == DISKCMD_FORMAT && strcmp(cmd.target, "sda1") == 0 && !cmd.fat &&
                strcmp(cmd.label, "RIODATA") == 0);
    KTEST_CHECK(parse("format sda1 vfat") == KERR_OK && cmd.fat && cmd.label[0] == '\0');
    KTEST_CHECK(parse("format sda1 xfs twelve_chars") == KERR_OK);
}

static void test_formats_that_are_not(void) {
    KTEST_CHECK(parse("format sda1") == KERR_INVAL);
    KTEST_CHECK(parse("format sda1 ext4") == KERR_INVAL);
    KTEST_CHECK(parse("format sda1 xfs thirteen_char") == KERR_INVAL);
    KTEST_CHECK(parse("format sda1 vfat twelve_chars") == KERR_INVAL); /* FAT keeps eleven */
    KTEST_CHECK(parse("format sda1 xfs a/b") == KERR_INVAL);
    KTEST_CHECK(parse("format sda1 xfs one two") == KERR_INVAL);
    KTEST_CHECK(parse("erase sda1") == KERR_INVAL);
    KTEST_CHECK(parse("") == KERR_INVAL);
    KTEST_CHECK(diskcmd_parse("format sda1 xfs", 6, &cmd) == KERR_INVAL); /* cut short */
}

static void test_an_eject(void) {
    struct diskcmd c;
    KTEST_CHECK(diskcmd_parse("eject sda\n", 10, &c) == KERR_OK);
    KTEST_CHECK(c.verb == DISKCMD_EJECT && strcmp(c.target, "sda") == 0);
    KTEST_CHECK(diskcmd_parse("check sda1", 10, &c) == KERR_OK && c.verb == DISKCMD_CHECK && strcmp(c.target, "sda1") == 0);
    KTEST_CHECK(diskcmd_parse("repair sda1\n", 12, &c) == KERR_OK && c.verb == DISKCMD_REPAIR);
    KTEST_CHECK(diskcmd_parse("repair sda1 hard", 16, &c) == KERR_INVAL);
    KTEST_CHECK(diskcmd_parse("eject", 5, &c) == KERR_INVAL);         /* of what */
    KTEST_CHECK(diskcmd_parse("eject sda now", 13, &c) == KERR_INVAL); /* nothing follows the disk */
    KTEST_CHECK(diskcmd_parse("mount sda1\n", 11, &c) == KERR_OK && c.verb == DISKCMD_MOUNT && strcmp(c.target, "sda1") == 0);
    KTEST_CHECK(diskcmd_parse("mount sda1 /etc", 15, &c) == KERR_INVAL); /* where is not the caller's to say */
}

static void test_a_partition_kept_or_not(void) {
    KTEST_CHECK(parse("table sda gpt 2048+1000:x 4096+2000:f") == KERR_OK);
    KTEST_CHECK(diskcmd_keeps(&cmd.table, 4096u, 2000u));
    KTEST_CHECK(!diskcmd_keeps(&cmd.table, 4096u, 2001u)); /* resized */
    KTEST_CHECK(!diskcmd_keeps(&cmd.table, 4097u, 2000u)); /* moved */
    KTEST_CHECK(parse("table sda gpt") == KERR_OK && !diskcmd_keeps(&cmd.table, 2048u, 1000u));
}

int main(void) {
    KTEST_RUN(test_a_table_over_the_whole_disk);
    KTEST_RUN(test_a_table_of_named_partitions);
    KTEST_RUN(test_the_table_taken_off);
    KTEST_RUN(test_tables_that_are_not);
    KTEST_RUN(test_a_format);
    KTEST_RUN(test_formats_that_are_not);
    KTEST_RUN(test_an_eject);
    KTEST_RUN(test_a_partition_kept_or_not);
    return ktest_failures();
}
