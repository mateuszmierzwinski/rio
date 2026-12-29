#include "core/sensorlist.h"

#include <string.h>

#include "ktest.h"

static struct sensorlist list;
static char text[256];

static void test_a_reading_moves_now_and_the_extremes(void) {
    memset(&list, 0, sizeof list);
    sensorlist_take(&list, "nvme0", "NVMe drive", 41850);
    KTEST_CHECK(list.count == 1u && list.entry[0].now == 41850 && list.entry[0].lowest == 41850 && list.entry[0].highest == 41850);
    sensorlist_take(&list, "nvme0", "ignored the second time", 44850);
    sensorlist_take(&list, "nvme0", "NVMe drive", 39850);
    sensorlist_take(&list, "nvme0", "NVMe drive", 40850);
    KTEST_CHECK(list.count == 1u && list.entry[0].now == 40850 && list.entry[0].lowest == 39850 && list.entry[0].highest == 44850);
    KTEST_CHECK(strcmp(list.entry[0].what, "NVMe drive") == 0);
}

static void test_a_sensor_with_its_own_extremes_is_taken_as_given(void) {
    memset(&list, 0, sizeof list);
    sensorlist_set(&list, "soc", "SoC die", 53595, 47971, 54871);
    sensorlist_set(&list, "soc", "SoC die", 50000, 47000, 54871);
    KTEST_CHECK(list.count == 1u && list.entry[0].now == 50000 && list.entry[0].lowest == 47000 && list.entry[0].highest == 54871);
}

static void test_the_text_is_a_line_a_sensor(void) {
    memset(&list, 0, sizeof list);
    sensorlist_set(&list, "soc", "SoC die (starfive,jh7110-temp)", 53595, 47971, 54871);
    sensorlist_take(&list, "nvme0", "NVMe drive", -1500);
    KTEST_CHECK(sensorlist_text(&list, text, sizeof text) == strlen(text));
    KTEST_CHECK(strcmp(text, "soc 53595 47971 54871 SoC die (starfive,jh7110-temp)\nnvme0 -1500 -1500 -1500 NVMe drive\n") == 0);
    KTEST_CHECK(sensorlist_text(&list, text, 60) == 53u); /* the second line does not fit: left out whole */
    KTEST_CHECK(strcmp(text, "soc 53595 47971 54871 SoC die (starfive,jh7110-temp)\n") == 0);
    KTEST_CHECK(sensorlist_text(&list, text, 0) == 0u);
}

static void test_a_full_list_and_long_names(void) {
    char name[8] = "s0";
    memset(&list, 0, sizeof list);
    for (uint32_t i = 0; i < SENSORLIST_MAX + 3u; i++) {
        name[1] = (char)('a' + i);
        sensorlist_take(&list, name, "one of many", (int32_t)i);
    }
    KTEST_CHECK(list.count == SENSORLIST_MAX);
    memset(&list, 0, sizeof list);
    sensorlist_take(&list, "a-name-longer-than-fits", "x", 1);
    KTEST_CHECK(strlen(list.entry[0].name) == SENSORLIST_NAME - 1u);
}

int main(void) {
    KTEST_RUN(test_a_full_list_and_long_names);
    KTEST_RUN(test_a_reading_moves_now_and_the_extremes);
    KTEST_RUN(test_a_sensor_with_its_own_extremes_is_taken_as_given);
    KTEST_RUN(test_the_text_is_a_line_a_sensor);
    return ktest_failures();
}
