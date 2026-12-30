#include "compose.h"

#include <stdbool.h>
#include <string.h>

#include "dice.h"
#include "weak.h"
#include "words.h"

#define ENDERS ",.;:?!"
#define CANDIDATES 5u

/* What a request's keys offer, sorted once before the text is made. */
struct composer {
    const struct compose_request *request;
    struct dice dice;
    uint16_t word[WORDS_MOST];
    uint32_t words;
    char letters[32];              /* the small letters of the set */
    char enders[sizeof ENDERS];    /* its marks that end a word */
    char signs[KEYSET_CODES];      /* its digits and other signs */
};

static bool is_small_letter(char ch) {
    return ch >= 'a' && ch <= 'z';
}

static bool is_capital(char ch) {
    return ch >= 'A' && ch <= 'Z';
}

/* One more character at the end of a short text that has room for it. */
static void append(char *text, size_t room, char ch) {
    size_t length = strlen(text);
    if (length + 1u < room) {
        text[length] = ch;
        text[length + 1u] = '\0';
    }
}

/* The keys of the set put where they belong: letters, enders, signs. Capitals are reached from their small letters. */
static void sort_the_keys(struct composer *c) {
    for (int ch = KEYSET_FIRST + 1; ch <= KEYSET_LAST; ch++) {
        if (!keyset_has(&c->request->keys, (char)ch) || is_capital((char)ch)) {
            continue;
        }
        if (is_small_letter((char)ch)) {
            append(c->letters, sizeof c->letters, (char)ch);
        } else if (strchr(ENDERS, ch) != NULL) {
            append(c->enders, sizeof c->enders, (char)ch);
        } else {
            append(c->signs, sizeof c->signs, (char)ch);
        }
    }
}

/* One to `most` characters of `among`, the weak ones likelier, as a token. */
static void pick_some(struct composer *c, const char *among, uint32_t least, uint32_t most, char *token) {
    uint32_t count = least + dice_throw(&c->dice, most - least + 1u);
    token[0] = '\0';
    for (uint32_t i = 0; i < count; i++) {
        append(token, COMPOSE_TOKEN_MAX, weak_pick(c->request->weight, among, dice_throw(&c->dice, 1u << 20)));
    }
}

/* How much a word exercises weak keys: its letters' weights, evened over its length. */
static uint32_t word_score(const struct composer *c, const char *word) {
    uint32_t sum = 0, length = (uint32_t)strlen(word);
    for (uint32_t i = 0; i < length && c->request->weight != NULL; i++) {
        sum += c->request->weight[(uint32_t)word[i]];
    }
    return length != 0 ? sum * 100u / length : 0;
}

/* A word of the list the keys can type: of a few thrown, the one that exercises the weak keys most. */
static const char *pick_a_word(struct composer *c) {
    const char *best = words_at(c->word[dice_throw(&c->dice, c->words)]);
    for (uint32_t i = 1; i < CANDIDATES; i++) {
        const char *other = words_at(c->word[dice_throw(&c->dice, c->words)]);
        if (word_score(c, other) > word_score(c, best)) {
            best = other;
        }
    }
    return best;
}

/* A word as a token: now and then with a capital first or a mark after it, where the keys have them. */
static void word_token(struct composer *c, char *token) {
    uint32_t dress = dice_throw(&c->dice, 6);
    char capital;
    strncpy(token, pick_a_word(c), COMPOSE_TOKEN_MAX - 2u);
    token[COMPOSE_TOKEN_MAX - 2u] = '\0';
    capital = (char)(token[0] - 'a' + 'A');
    if (dress < 2u && is_small_letter(token[0]) && keyset_has(&c->request->keys, capital)) {
        token[0] = capital;
    }
    if (dress == 2u && c->enders[0] != '\0') {
        append(token, COMPOSE_TOKEN_MAX, weak_pick(c->request->weight, c->enders, dice_throw(&c->dice, 1u << 20)));
    }
}

/* The next token: mostly a word (a syllable while words are few), sometimes digits or signs. */
static void next_token(struct composer *c, char *token) {
    bool signs_turn = c->signs[0] != '\0' && (c->letters[0] == '\0' || dice_throw(&c->dice, 5) == 0);
    if (signs_turn) {
        pick_some(c, c->signs, 1, 3, token);
    } else if (c->words >= COMPOSE_WORDS_FEW) {
        word_token(c, token);
    } else if (c->letters[0] != '\0') {
        pick_some(c, c->letters, 2, 4, token);
    } else {
        pick_some(c, c->enders, 1, 2, token);
    }
}

/* Tokens a space apart until the next would pass the limit. */
static size_t fill(struct composer *c, char *out, size_t limit) {
    char token[COMPOSE_TOKEN_MAX];
    size_t length = 0;
    for (;;) {
        size_t more;
        next_token(c, token);
        more = strlen(token) + (length != 0 ? 1u : 0u);
        if (more == 0 || length + more > limit) {
            break;
        }
        if (length != 0) {
            out[length++] = ' ';
        }
        memcpy(out + length, token, strlen(token));
        length += strlen(token);
    }
    out[length] = '\0';
    return length;
}

size_t compose_text(const struct compose_request *request, char *out, size_t room) {
    static struct composer c; /* too large for a small stack; the program has one thread */
    size_t limit = room == 0 ? 0 : request->length < room - 1u ? request->length : room - 1u;
    if (room == 0) {
        return 0;
    }
    memset(&c, 0, sizeof c);
    c.request = request;
    c.dice = dice_seeded(request->seed);
    c.words = words_filter(&request->keys, c.word, WORDS_MOST);
    sort_the_keys(&c);
    return fill(&c, out, limit);
}
