/* procfiles — the generated files under /proc and /sys that describe the
 * running process and the machine, in the formats Linux software parses.
 */
#ifndef MINIKERN_KERNEL_PROCFILES_H
#define MINIKERN_KERNEL_PROCFILES_H

#include <stdbool.h>
#include <stdint.h>

/* Registers every file here with procfs and the device nodes with synthfs. */
void procfiles_install(void);

/* Who reads the die's temperature for `/dev/system_info`: false from it when
 * the sensor gave nothing to believe. Without one the area says "no value". */
void procfiles_set_thermometer(bool (*read)(int32_t *millidegrees));

#endif
