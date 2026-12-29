/* plan: erasing a volume, erasing a disk and applying a layout, as the steps they come to. */
#include <stdio.h>
#include <string.h>

#include "plan.h"

static int failures;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static const char DISKS[] =
    "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S\n"
    "part nvme0n1p1 nvme0n1 2048 1048576 vfat mounted,boot,protected /boot BOOT\n"
    "part nvme0n1p2 nvme0n1 1050624 249018368 xfs mounted,root,protected / ROOT\n"
    "disk sda usb 30979129856 512 dos removable Memorex USB Flash Drive\n"
    "part sda1 sda 2048 20971520 xfs - - -\n"
    "part sda2 sda 20973568 39532544 vfat mounted /volumes/OLD OLD\n";

static struct disklist list;
static struct plan plan;
static char said[64];

static void test_erasing_a_volume(void) {
    CHECK(plan_erase_volume(&list, 3, true, "My Photos", &plan) && plan.count == 3);
    CHECK(plan.step[0].kind == PLAN_UNMOUNT && strcmp(plan.step[0].text, "/volumes/OLD") == 0);
    CHECK(plan.step[1].kind == PLAN_ASK && strcmp(plan.step[1].text, "format sda2 vfat MyPhotos") == 0);
    CHECK(plan.step[2].kind == PLAN_MOUNT && strcmp(plan.step[2].text, "sda2") == 0);
    CHECK(strcmp(plan.step[2].fstype, "vfat") == 0 && strcmp(plan.step[2].at, "/volumes/MyPhotos") == 0);
    CHECK(plan_erase_volume(&list, 2, false, "", &plan) && plan.count == 2); /* not mounted, no label */
    CHECK(strcmp(plan.step[0].text, "format sda1 xfs") == 0 && strcmp(plan.step[1].at, "/volumes/sda1") == 0);
}

static void test_the_systems_volumes_are_not_erased(void) {
    CHECK(!plan_erase_volume(&list, 0, true, "X", &plan) && plan.count == 0);
    CHECK(!plan_erase_volume(&list, 1, false, "X", &plan) && plan.count == 0);
    CHECK(!plan_erase_disk(&list, 0, true, false, "X", &plan) && plan.count == 0);
    CHECK(!plan_erase_volume(&list, 99, false, "X", &plan) && !plan_erase_disk(&list, 99, true, false, "X", &plan));
}

static void test_erasing_a_disk(void) {
    CHECK(plan_erase_disk(&list, 1, true, false, "STICK", &plan) && plan.count == 4);
    CHECK(plan.step[0].kind == PLAN_UNMOUNT && strcmp(plan.step[0].text, "/volumes/OLD") == 0);
    CHECK(strcmp(plan.step[1].text, "table sda gpt") == 0);
    CHECK(strcmp(plan.step[2].text, "format sda1 xfs STICK") == 0);
    CHECK(plan.step[3].kind == PLAN_MOUNT && strcmp(plan.step[3].at, "/volumes/STICK") == 0);
    CHECK(plan_erase_disk(&list, 1, false, true, "", &plan) && strcmp(plan.step[1].text, "table sda dos") == 0);
}

static void test_a_layout(void) {
    struct disklist_layout y;
    disklist_layout_of(&list, 1, &y);
    CHECK(disklist_layout_split(&y, 0));
    snprintf(y.slice[1].label, sizeof y.slice[1].label, "NEW ONE");
    y.slice[1].fat = true;
    CHECK(plan_layout(&y, &plan) && plan.count == 3);
    CHECK(strcmp(plan.step[0].text, "table sda dos 2048+10485760:x 10487808+10485760:f 20973568+39532544:f") == 0);
    CHECK(strcmp(plan.step[1].text, "format sda1 xfs") == 0); /* halved: no longer what it was */
    CHECK(strcmp(plan.step[2].text, "format sda2 vfat NEWONE") == 0);
    disklist_layout_of(&list, 1, &y); /* nothing changed: the table alone */
    CHECK(plan_layout(&y, &plan) && plan.count == 1);
}

static void test_what_a_step_is_called(void) {
    CHECK(plan_erase_disk(&list, 1, true, false, "S", &plan));
    plan_say(&plan.step[0], said, sizeof said);
    CHECK(strcmp(said, "Unmounting /volumes/OLD…") == 0);
    plan_say(&plan.step[1], said, sizeof said);
    CHECK(strcmp(said, "Writing the partition table…") == 0);
    plan_say(&plan.step[2], said, sizeof said);
    CHECK(strcmp(said, "Formatting sda1…") == 0);
    plan_say(&plan.step[3], said, sizeof said);
    CHECK(strcmp(said, "Mounting sda1…") == 0);
}

static void test_the_mount_button(void) {
    static struct disklist other;
    disklist_parse("disk sda usb 30979129856 512 gpt removable Stick\n"
                   "part sda1 sda 2048 60502016 xfs - - My Stick\n", &other);
    CHECK(plan_mount_or_unmount(&list, 3, &plan) && plan.count == 1); /* mounted: it comes off */
    CHECK(plan.step[0].kind == PLAN_UNMOUNT && strcmp(plan.step[0].text, "/volumes/OLD") == 0);
    CHECK(plan_mount_or_unmount(&list, 2, &plan) && plan.count == 1); /* no label: by its name */
    CHECK(plan.step[0].kind == PLAN_MOUNT && strcmp(plan.step[0].at, "/volumes/sda1") == 0);
    CHECK(strcmp(plan.step[0].text, "sda1") == 0 && strcmp(plan.step[0].fstype, "xfs") == 0);
    CHECK(plan_mount_or_unmount(&other, 0, &plan) && strcmp(plan.step[0].at, "/volumes/MyStick") == 0);
    CHECK(!plan_mount_or_unmount(&list, 99, &plan) && plan.count == 0);
}

static void test_where_a_volume_is_mounted(void) {
    static const char disks[] = "disk sdb usb 30979129856 512 dos removable Memorex USB Flash Drive\n"
                                "part sdb1 sdb 2048 30251008 vfat mounted /volumes/FATSTICK FATSTICK\n"
                                "part sdb2 sdb 30253056 30253056 xfs - - DATA\n";
    char at[32];
    CHECK(plan_mounted_at(disks, "sdb1", at, sizeof at) && strcmp(at, "/volumes/FATSTICK") == 0);
    CHECK(!plan_mounted_at(disks, "sdb2", at, sizeof at)); /* listed, not mounted */
    CHECK(!plan_mounted_at(disks, "sdb", at, sizeof at) && !plan_mounted_at(disks, "sdq1", at, sizeof at));
    CHECK(!plan_mounted_at(disks, "sdb1", at, 8)); /* a place that does not fit is not cut */
}

int main(void) {
    test_where_a_volume_is_mounted();
    disklist_parse(DISKS, &list);
    test_erasing_a_volume();
    test_the_systems_volumes_are_not_erased();
    test_erasing_a_disk();
    test_a_layout();
    test_what_a_step_is_called();
    test_the_mount_button();
    if (failures == 0) {
        printf("plan_test: every check passed\n");
    }
    return failures == 0 ? 0 : 1;
}
