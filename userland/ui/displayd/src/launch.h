/* launch — what the desktop's icons and the panel's Menu start (plan E4.3,
 * Matt 2026-12-23: a desktop to click through, not a picture of one).
 *
 * Two fixed lists: the icons down the desktop's left side (a double click
 * starts one), and the Menu's rows (one click). An entry names a program by
 * its full path and its arguments; displayd starts it and forgets it, and
 * the program opens its own window like any other (it must be named in the
 * areas policy to be let in). Pure: the lists, where things are on the
 * screen. The Menu's layout and picture are menu.h's. */
#ifndef DISPLAYD_LAUNCH_H
#define DISPLAYD_LAUNCH_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "effects.h"
#include "icons.h"
#include "text.h"

#define LAUNCH_ARGS_MAX 4u

struct launch_entry {
    enum icon icon;
    const char *label;
    const char *argv[LAUNCH_ARGS_MAX + 1u]; /* argv[0] a full path; NULL-ended; argv[0] NULL: nothing to start */
    bool hibernates; /* it asks the machine to hibernate: a refusal is worth telling (launch_refusal) */
};

#define LAUNCH_NOTICE 96u /* room for what launch_refusal writes */

/* What to tell the person when the machine would not hibernate, from
 * minikern's /proc/hibernate (its "result:" and "state:" lines) read a
 * moment after the tool was started: "Cannot hibernate: <the state>" into
 * out (room LAUNCH_NOTICE) and true. False when the last try succeeded, or
 * the text says nothing of one. */
bool launch_refusal(const char *proc_hibernate, char *out);

/* The desktop's icons, top to bottom, and the Menu's own rows (the programs
 * it shows before its submenus). */
/* The desktop's icons: the fixed ones, then one for each disk nothing can
 * be read from (launch_take_unformatted), which opens the formatter. */
const struct launch_entry *launch_desktop(uint32_t *count);

/* How many of the desktop's icons are always there: the first ones. */
uint32_t launch_desktop_fixed(void);

#define LAUNCH_UNFORMATTED 2u /* icons for disks that are not formatted, at most */
#define LAUNCH_DISK_NAME 16u

/* The disks of the kernel's list (/proc/disks) that hold nothing readable
 * and are not the system's: each volume on them of no known kind, none
 * mounted. Their names into `names`; how many, at most LAUNCH_UNFORMATTED. */
uint32_t launch_unformatted(const char *proc_disks, char names[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME]);

/* Those disks taken as the desktop's last icons. True when they are other
 * than the ones there were: the desktop draws its icons again. */
bool launch_take_unformatted(char names[LAUNCH_UNFORMATTED][LAUNCH_DISK_NAME], uint32_t count);
const struct launch_entry *launch_menu(uint32_t *count);
#define LAUNCH_VOLUMES 6u /* icons for the volumes of disks that may be pulled out, at most */

/* A mounted volume of a disk that came after the boot: the disk it is on,
 * what its icon is called (its label, or its name), where it is mounted. */
struct launch_volume {
    char disk[LAUNCH_DISK_NAME];
    char name[24];  /* the volume's own name ("sdb1"): what it is mounted by */
    char label[24];
    char at[64];    /* where it is mounted; "" while it is not */
};

/* Those volumes of the kernel's list (/proc/disks): each partition with a
 * filesystem of a disk it calls removable, **mounted or not** (Matt,
 * 2026-12-29: a disk is mounted when it is opened, and until then "stays
 * same disk icon, just not present in filesystem"). How many, at most
 * LAUNCH_VOLUMES. */
uint32_t launch_removable(const char *proc_disks, struct launch_volume out[LAUNCH_VOLUMES]);

/* Them taken as the desktop's icons after the fixed ones (a press opens the
 * volume in Files, mounting it first when it is not: Disk Utility's -open). True when they are other than the ones there were. */
bool launch_take_removable(const struct launch_volume *v, uint32_t count);

#define LAUNCH_ICON_MENU 4u /* rows of a desktop icon's right-click menu, at most */

/* What a right click on desktop icon `icon` offers (Matt, 2026-12-29):
 * "Open"; for a file or folder of the desktop "Copy"; "Details" for
 * anything that is a place on a disk (Files tells them in a small window);
 * and for a volume that may be pulled out "Safely remove", which starts Disk
 * Utility's removal. How many rows; 0 for no such icon or one that starts
 * nothing. */
uint32_t launch_icon_menu(uint32_t icon, struct launch_entry out[LAUNCH_ICON_MENU]);

#define LAUNCH_MODEL 48u

/* The kernel's count of disks pulled out with a volume still mounted, and
 * the last one's model, from /proc/diskctl ("pulled-in-use <n> <model>").
 * False when the text has no such line. */
bool launch_pulled(const char *proc_diskctl, uint32_t *count, char model[LAUNCH_MODEL]);

/* The warning for such a disk: Disk Utility's small window about it. The
 * entry lasts until the next call. */
const struct launch_entry *launch_pulled_warning(const char *model);


/* The Menu's submenus (Matt, 2026-12-27; Multimedia 2026-12-29), in the order it shows them. */
enum launch_category { LAUNCH_ACCESSORIES, LAUNCH_GAMES, LAUNCH_GRAPHICS, LAUNCH_MULTIMEDIA, LAUNCH_SYSTEM, LAUNCH_CATEGORIES };

const char *launch_category_name(enum launch_category c);
enum icon launch_category_icon(enum launch_category c);
const struct launch_entry *launch_category(enum launch_category c, uint32_t *count);

/* The icon of a window titled `title`: that of the Menu's entry whose name
 * (or one of its submenus') the title begins with ("Terminal", "Files: /etc"), else the plain
 * program's. A title is a program's word: it picks a picture, nothing more. */
enum icon launch_icon_for(const char *title);

/* ── the desktop is a folder (Matt, 2026-12-29) ───────────────────────────
 * What is in LAUNCH_DESKTOP_DIR shows as icons after the disks; every icon
 * stands in a cell of a grid (deskgrid.h) and can be moved. */
#define LAUNCH_DESKTOP_DIR "/root/Desktop"
#define LAUNCH_FILES 24u /* files and folders of the desktop shown, at most */
#define LAUNCH_FILE_NAME 64u

struct launch_file {
    char name[LAUNCH_FILE_NAME];
    bool dir;
    long long modified; /* seconds since 1970 */
};

/* The desktop folder's entries as a look found them, taken as icons (a
 * folder opens in Files, a file in the editor). True when they changed. */
bool launch_take_files(const struct launch_file *f, uint32_t count);

/* The screen the icons stand on: `width` pixels of it are the desktop's
 * (left of the panel), `height` its height. The grid is sized by it. */
void launch_screen(int32_t width, int32_t height);

/* Icon `i` dropped at screen (x, y): it takes the cell there, or the nearest
 * free one. True when it moved. */
bool launch_icon_drop(uint32_t i, int32_t x, int32_t y);

/* The icons brought into line: packed in the order they stand, or sorted
 * (the disks first, as they are; then the desktop's own by name, by kind
 * with folders first, or by date with the newest first). */
enum launch_sort { LAUNCH_SORT_NONE, LAUNCH_SORT_NAME, LAUNCH_SORT_TYPE, LAUNCH_SORT_DATE };
void launch_icons_pack(enum launch_sort by);

/* Where the icons stand, as text to keep in a file, and taken back from it. */
uint32_t launch_places_text(char *out, uint32_t room);
void launch_places_take(const char *text);

/* The bare desktop's right-click menu, and a row's second list. A row whose
 * argv[0] begins "sub:" opens the list of that name; one that begins
 * "desk:" is displayd's own to do ("desk:align", "desk:sort-name",
 * "desk:sort-type", "desk:sort-date"); any other starts a program. */
const struct launch_entry *launch_desktop_menu(uint32_t *count);
const struct launch_entry *launch_submenu(const char *name, uint32_t *count);

/* Where desktop icon `i` is on a screen `height` tall: the picture and its
 * name under it (desktop_icons draws by the same rule). */
struct canvas_rect launch_icon_box(int32_t height, uint32_t i);

/* The desktop icon at screen (x, y), or -1. */
int32_t launch_icon_at(int32_t height, int32_t x, int32_t y);

/* The task manager a press on the panel's meter `meter` opens, on that
 * meter's tab; NULL for no such meter. */
const struct launch_entry *launch_task_manager(int32_t meter);

/* The mixer the panel's sound icon opens. */
const struct launch_entry *launch_mixer(void);

/* System Settings opened on its Sound view: where the panel's volume sheet sends for more. */
const struct launch_entry *launch_sound_settings(void);

/* The machine's own actions (hibernate, restart, shut down): icons in a row
 * at the menu's foot, each with its name under it, not rows of it. */
const struct launch_entry *launch_power(uint32_t *count);

#endif
