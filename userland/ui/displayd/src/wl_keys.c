/* wl_keys — X keysyms (what vncd hands displayd) as evdev key codes on the US
 * keymap (what Wayland clients take, data/us.xkb): plan E4.8. A letter's or a
 * digit's code is the same with or without Shift; the client applies the
 * modifiers it was told about. */
#include "wl_server.h"

/* Codes of the four keyboard rows, by the keysym each key gives unshifted,
 * and the shifted keysym of each beside it. */
struct key {
    uint32_t keysym, shifted, code;
};

static const struct key keys[] = {
    {'1', '!', 2}, {'2', '@', 3}, {'3', '#', 4}, {'4', '$', 5}, {'5', '%', 6}, {'6', '^', 7}, {'7', '&', 8},
    {'8', '*', 9}, {'9', '(', 10}, {'0', ')', 11}, {'-', '_', 12}, {'=', '+', 13},
    {'q', 'Q', 16}, {'w', 'W', 17}, {'e', 'E', 18}, {'r', 'R', 19}, {'t', 'T', 20}, {'y', 'Y', 21}, {'u', 'U', 22},
    {'i', 'I', 23}, {'o', 'O', 24}, {'p', 'P', 25}, {'[', '{', 26}, {']', '}', 27},
    {'a', 'A', 30}, {'s', 'S', 31}, {'d', 'D', 32}, {'f', 'F', 33}, {'g', 'G', 34}, {'h', 'H', 35}, {'j', 'J', 36},
    {'k', 'K', 37}, {'l', 'L', 38}, {';', ':', 39}, {'\'', '"', 40}, {'`', '~', 41}, {'\\', '|', 43},
    {'z', 'Z', 44}, {'x', 'X', 45}, {'c', 'C', 46}, {'v', 'V', 47}, {'b', 'B', 48}, {'n', 'N', 49}, {'m', 'M', 50},
    {',', '<', 51}, {'.', '>', 52}, {'/', '?', 53}, {' ', ' ', 57},
};

/* The keys with no printing keysym: X's 0xff.. names. */
static const struct key specials[] = {
    {0xff1b, 0, 1},   /* Escape */      {0xff08, 0, 14},  /* BackSpace */ {0xff09, 0, 15},  /* Tab */
    {0xff0d, 0, 28},  /* Return */      {0xffe3, 0, 29},  /* Control_L */ {0xffe1, 0, 42},  /* Shift_L */
    {0xffe2, 0, 54},  /* Shift_R */     {0xffe9, 0, 56},  /* Alt_L */     {0xffe5, 0, 58},  /* Caps_Lock */
    {0xffbe, 0, 59},  /* F1 */          {0xffbf, 0, 60},  {0xffc0, 0, 61}, {0xffc1, 0, 62}, {0xffc2, 0, 63},
    {0xffc3, 0, 64},  {0xffc4, 0, 65},  {0xffc5, 0, 66},  {0xffc6, 0, 67}, /* F10 */ {0xffc7, 0, 87},
    {0xffc8, 0, 88},  /* F12 */         {0xffe4, 0, 97},  /* Control_R */ {0xffea, 0, 100}, /* Alt_R */
    {0xff50, 0, 102}, /* Home */        {0xff52, 0, 103}, /* Up */        {0xff55, 0, 104}, /* Prior */
    {0xff51, 0, 105}, /* Left */        {0xff53, 0, 106}, /* Right */     {0xff57, 0, 107}, /* End */
    {0xff54, 0, 108}, /* Down */        {0xff56, 0, 109}, /* Next */      {0xff63, 0, 110}, /* Insert */
    {0xffff, 0, 111}, /* Delete */      {0xffeb, 0, 125}, /* Super_L */
};

uint32_t wls_evdev_of_keysym(uint32_t keysym) {
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (keys[i].keysym == keysym || keys[i].shifted == keysym) {
            return keys[i].code;
        }
    }
    for (size_t i = 0; i < sizeof specials / sizeof specials[0]; i++) {
        if (specials[i].keysym == keysym) {
            return specials[i].code;
        }
    }
    return 0u;
}
