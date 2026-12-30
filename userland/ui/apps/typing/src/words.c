#include "words.h"

static const char *const list[] = {
    /* the home row and its two inner keys */
    "a", "as", "ad", "add", "ask", "all", "lad", "sad", "dad", "fad", "fall", "lass", "salad", "flask", "alas", "gas", "has",
    "had", "hall", "half", "glad", "shall", "dash", "flash", "lag", "sag", "hash", "gash", "slag", "flag", "glass", "jag",
    /* with r, u, e, i */
    "rug", "hug", "jug", "fur", "jar", "far", "dark", "hard", "lark", "dull", "full", "hull", "gull", "dusk", "husk", "rush",
    "lush", "surf", "he", "she", "his", "her", "hers", "is", "if", "ride", "side", "hide", "like", "life", "file", "field",
    "fire", "hire", "desk", "idea", "seed", "feed", "feel", "heel", "real", "deal", "seal", "lead", "read", "red", "led", "fed",
    "fish", "dish", "kiss", "kid", "lid", "rid", "said", "sail", "fail", "jail", "hail", "rail", "girl", "fresh", "fried",
    "large", "eagle", "edge", "ledge", "regular", "figure", "safe", "sure", "use", "used", "fuel", "rule", "due", "glue",
    "shelf", "share", "shade", "grade", "glide", "slide", "raise", "arise", "sigh", "high",
    /* with w, o, q, p, t, y */
    "we", "who", "how", "low", "row", "show", "slow", "flow", "grow", "glow", "wood", "good", "food", "door", "floor", "road",
    "load", "old", "gold", "hold", "sold", "fold", "word", "work", "world", "would", "wide", "wise", "wire", "wife", "walk",
    "wall", "was", "saw", "law", "raw", "draw", "jaw", "our", "hour", "four", "pour", "house", "horse", "goose", "loose",
    "of", "or", "for", "so", "do", "go", "dog", "log", "fog", "jog", "look", "hook", "pear", "pair", "paid", "page", "pass",
    "pie", "pipe", "ripe", "rope", "hope", "people", "please", "sleep", "keep", "deep", "help", "jeep", "pull", "push",
    "queue", "equal", "quad", "squad", "quire", "require", "the", "they", "that", "this", "these", "those", "there", "their",
    "to", "too", "two", "at", "it", "its", "yet", "yes", "you", "your", "year", "day", "say", "stay", "play", "pay", "way",
    "today", "try", "dry", "sky", "type", "typist", "key", "eye", "easy", "ready", "party", "story", "pretty", "quiet",
    "quite", "quit", "quote", "tree", "three", "street", "sheet", "feet", "great", "treat", "eat", "seat", "heat", "late",
    "gate", "date", "rate", "water", "after", "letter", "little", "title", "kite", "white", "write", "writer", "right",
    "fight", "sight", "eight", "light", "short", "sport", "start", "state", "taste", "test", "rest",
    "list", "last", "fast", "past", "post", "lost", "just", "trust", "first", "third", "thirty", "forty", "fifty", "duty",
    /* with v, m, c, x, z, b, n */
    "me", "my", "am", "him", "them", "from", "home", "some", "come", "came", "game", "same", "name", "time", "more", "most",
    "make", "made", "move", "love", "live", "give", "gave", "have", "five", "over", "very", "every", "ever", "even", "seven",
    "map", "arm", "farm", "warm", "form", "room", "summer", "mother", "music", "mouse", "meet", "meal", "milk", "mile",
    "cat", "car", "cup", "coat", "cold", "cool", "calm", "call", "case", "city", "class", "clear", "close", "clock", "color",
    "ice", "nice", "rice", "price", "voice", "place", "face", "pack", "back", "black", "quick", "check", "such", "much",
    "each", "teach", "reach", "watch", "school", "score", "circle", "six", "fix", "mix", "box", "fox", "tax", "wax", "axe",
    "extra", "exact", "text", "next", "relax", "zoo", "zip", "size", "lazy", "prize", "quiz", "pizza", "zero", "dozen",
    "froze", "wizard", "be", "by", "but", "big", "bag", "bed", "bus", "boy", "book", "blue", "bird", "bear", "both", "best",
    "better", "about", "above", "table", "able", "job", "web", "no", "not", "now", "new", "on", "one", "in", "an", "and",
    "can", "man", "men", "ten", "nine", "run", "sun", "fun", "son", "win", "pen", "pin", "tin", "then", "than", "when",
    "want", "went", "sent", "hand", "land", "sand", "stand", "find", "kind", "mind", "wind", "window", "open", "often",
    "never", "under", "number", "night", "north", "nothing", "morning", "evening", "garden", "green", "brown", "orange",
    "long", "song", "strong", "young", "thing", "think", "thank", "bring", "begin", "between", "behind", "finger", "learn",
    "listen", "line", "lunch", "bench", "branch", "friend", "front", "money", "month", "moon", "noon", "soon", "town",
    "down", "know", "known", "snow", "station", "question", "answer", "lesson", "reason", "season", "person", "paper",
    "pencil", "picture", "practice", "rhythm", "keyboard", "screen", "minute", "second", "steady",
};

uint32_t words_count(void) {
    return (uint32_t)(sizeof list / sizeof list[0]);
}

const char *words_at(uint32_t index) {
    return index < words_count() ? list[index] : "";
}

uint32_t words_filter(const struct keyset *keys, uint16_t *out, uint32_t room) {
    uint32_t found = 0;
    for (uint32_t i = 0; i < words_count() && found < room; i++) {
        if (keyset_covers(keys, list[i])) {
            out[found++] = (uint16_t)i;
        }
    }
    return found;
}
