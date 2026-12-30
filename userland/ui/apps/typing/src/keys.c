#include "keys.h"

char keys_character(uint32_t keysym) {
    return keysym >= 0x20u && keysym <= 0x7eu ? (char)keysym : 0;
}
