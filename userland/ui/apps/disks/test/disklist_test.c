/* disklist: the kernel's list of disks parsed, a layout edited, and the lines asked of the kernel. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "disklist.h"

static int failures;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            failures++;                                                       \
        }                                                                     \
    } while (0)

/* The board with a 29.5 GiB stick: the stick's two partitions out of order, as slots may be. */
static const char DISKS[] =
    "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S\n"
    "part nvme0n1p1 nvme0n1 2048 1048576 vfat mounted,boot,protected /boot BOOT\n"
    "part nvme0n1p2 nvme0n1 1050624 249018368 xfs mounted,root,protected / ROOT\n"
    "disk sda usb 30979129856 512 dos removable Memorex USB Flash Drive\n"
    "part sda2 sda 20973568 39532544 vfat mounted,ro /volumes/MY_STICK MY STICK\n"
    "part sda1 sda 2048 20971520 xfs - - -\n"
    "noise that is not a line of the list\n"
    "disk mmcblk1 sd 15931539456 512 none fixed -\n"
    "part mmcblk1 mmcblk1 0 31116288 unknown - - -\n";

static struct disklist list;
static struct disklist_layout lay;
static char line[256];

static void test_the_list(void) {
    uint32_t parts[DISKLIST_TABLE];
    disklist_parse(DISKS, &list);
    CHECK(list.disks == 3 && list.parts == 5);
    CHECK(strcmp(list.disk[0].name, "nvme0n1") == 0 && strcmp(list.disk[0].role, "system") == 0);
    CHECK(list.disk[1].bytes == 30979129856ull && list.disk[1].sector == 512);
    CHECK(strcmp(list.disk[1].model, "Memorex USB Flash Drive") == 0 && list.disk[2].model[0] == '\0');
    CHECK(list.part[0].boot && list.part[0].guarded && list.part[0].mounted && !list.part[0].root);
    CHECK(list.part[1].root && strcmp(list.part[1].mount, "/") == 0);
    CHECK(strcmp(list.part[2].label, "MY STICK") == 0 && list.part[2].readonly && !list.part[2].guarded);
    CHECK(list.part[3].mount[0] == '\0' && list.part[3].label[0] == '\0' && !list.part[3].mounted);
    CHECK(disklist_parts_of(&list, 1, parts) == 2 && parts[0] == 3 && parts[1] == 2); /* as they lie */
    CHECK(disklist_parts_of(&list, 2, parts) == 1 && disklist_is_whole(&list, parts[0]));
    CHECK(!disklist_is_whole(&list, 3) && disklist_parts_of(&list, 9, parts) == 0);
}

static void test_nothing_to_parse(void) {
    struct disklist empty;
    disklist_parse(NULL, &empty);
    CHECK(empty.disks == 0 && empty.parts == 0);
    disklist_parse("disk\npart sda1\ndisk sda usb 100 0 gpt fixed -\n", &empty);
    CHECK(empty.disks == 0 && empty.parts == 0);
}

static void test_sizes(void) {
    char text[24];
    disklist_size(30979129856ull, text, sizeof text);
    CHECK(strcmp(text, "28.9 GiB") == 0);
    disklist_size(536870912ull, text, sizeof text);
    CHECK(strcmp(text, "512 MiB") == 0);
    disklist_size(1536ull * 1048576ull, text, sizeof text);
    CHECK(strcmp(text, "1.50 GiB") == 0);
    disklist_size(100, text, sizeof text);
    CHECK(strcmp(text, "100 bytes") == 0);
}

static void test_a_disks_layout(void) {
    disklist_layout_of(&list, 1, &lay);
    CHECK(strcmp(lay.disk, "sda") == 0 && !lay.gpt && lay.count == 2 && lay.table_fixed);
    CHECK(lay.slice[0].first == 2048 && lay.slice[0].kept && !lay.slice[0].locked && !lay.slice[0].fat);
    CHECK(lay.slice[1].locked && lay.slice[1].fat && strcmp(lay.slice[1].name, "sda2") == 0);
    CHECK(lay.from == 2048 && lay.until == 60506112); /* 60506113 sectors, cut to a mebibyte */
    CHECK(!disklist_layout_changed(&list, 1, &lay));
    CHECK(!disklist_layout_kind(&lay, true));      /* a mounted volume is in the table */
    CHECK(!disklist_layout_remove(&lay, 1));       /* and may not go */
    CHECK(!disklist_layout_resize(&lay, 1, -100)); /* nor change */
    CHECK(!disklist_layout_split(&lay, 1));
    CHECK(disklist_table_line(&lay, line, sizeof line) != 0);
    CHECK(strcmp(line, "table sda dos 2048+20971520:x 20973568+39532544:f") == 0);
}

static void test_edits(void) {
    disklist_layout_of(&list, 1, &lay);
    CHECK(disklist_layout_resize(&lay, 0, -5120)); /* 5 GiB shorter */
    CHECK(lay.slice[0].sectors == 20971520 - 5120 * 2048 && !lay.slice[0].kept);
    CHECK(disklist_layout_changed(&list, 1, &lay));
    CHECK(disklist_layout_add(&lay, true)); /* the gap just made */
    CHECK(lay.count == 3 && lay.slice[1].first == 2048 + lay.slice[0].sectors && lay.slice[1].sectors == 5120 * 2048);
    CHECK(lay.slice[1].fat && !lay.slice[1].kept && lay.slice[2].locked);
    CHECK(!disklist_layout_resize(&lay, 1, 1)); /* the next slice is right behind it */
    CHECK(disklist_layout_split(&lay, 0) && lay.count == 4);
    CHECK(lay.slice[0].sectors + lay.slice[1].sectors == 20971520 - 5120 * 2048);
    CHECK(!disklist_layout_add(&lay, false) && !disklist_layout_split(&lay, 0)); /* the table is full */
    CHECK(disklist_layout_remove(&lay, 1) && lay.count == 3);
    CHECK(disklist_layout_resize(&lay, 0, 1 << 20) && lay.slice[0].first + lay.slice[0].sectors == lay.slice[1].first);
    CHECK(!disklist_layout_resize(&lay, 0, -(1 << 30)) || lay.slice[0].sectors == 4 * 2048); /* never under 4 MiB */
}

static void test_a_disk_without_a_table(void) {
    char name[DISKLIST_NAME + 4];
    disklist_layout_of(&list, 2, &lay);
    CHECK(lay.count == 0 && lay.gpt && !lay.table_fixed);
    CHECK(disklist_layout_add(&lay, false) && lay.count == 1 && lay.slice[0].first == 2048);
    CHECK(lay.slice[0].first + lay.slice[0].sectors == lay.until && lay.until < lay.disk_sectors - 33);
    CHECK(disklist_layout_changed(&list, 2, &lay));
    disklist_slice_name(&lay, 0, name);
    CHECK(strcmp(name, "mmcblk1p1") == 0);
    CHECK(disklist_layout_kind(&lay, false) && lay.slice[0].first + lay.slice[0].sectors <= lay.until);
    CHECK(disklist_table_line(&lay, line, sizeof line) != 0 && strncmp(line, "table mmcblk1 dos 2048+", 23) == 0);
    CHECK(disklist_layout_remove(&lay, 0) && disklist_table_line(&lay, line, sizeof line) != 0);
    CHECK(strcmp(line, "table mmcblk1 none") == 0);
    CHECK(disklist_table_line(&lay, line, 8) == 0);
    disklist_layout_of(&list, 1, &lay);
    disklist_slice_name(&lay, 1, name);
    CHECK(strcmp(name, "sda2") == 0);
}

static void test_lines_and_labels(void) {
    char label[16];
    CHECK(disklist_format_line("sda1", false, "DATA", line, sizeof line) != 0 && strcmp(line, "format sda1 xfs DATA") == 0);
    CHECK(disklist_format_line("sda2", true, "", line, sizeof line) != 0 && strcmp(line, "format sda2 vfat") == 0);
    CHECK(disklist_format_line("sda2", true, NULL, line, 6) == 0);
    disklist_label("My stick! 2026 and more", true, label, sizeof label);
    CHECK(strcmp(label, "Mystick2026") == 0);
    disklist_label("My stick! 2026 and more", false, label, sizeof label);
    CHECK(strcmp(label, "Mystick2026a") == 0);
    disklist_label(NULL, false, label, sizeof label);
    CHECK(label[0] == '\0');
}

int main(void) {
    test_the_list();
    test_nothing_to_parse();
    test_sizes();
    test_a_disks_layout();
    test_edits();
    test_a_disk_without_a_table();
    test_lines_and_labels();
    if (failures == 0) {
        printf("disklist_test: every check passed\n");
    }
    return failures == 0 ? 0 : 1;
}
