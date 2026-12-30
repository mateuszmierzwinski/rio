# rio-typing

Typing Tutor (Matt, 2026-12-30: a program "to learn fast typing without looking"). A course of 28 lessons from the
home row outwards on a US keyboard, free practice that leans towards the learner's weak keys, and two speed tests.
A drawn keyboard and two drawn hands show the key and the finger to use. Everything is RIO's own: the lessons, the
texts, the word list, the pictures (all drawn in code) and the layout. English only. A window of libui.

```
rio-typing            the tutor's window
rio-typing -version   the version, and nothing else
```

## The course

| Unit | Lessons |
|---|---|
| 1. The home row | 1 F J, 2 D K, 3 S L, 4 A ;, 5 the home row together, 6 G H |
| 2. The top row | 7 R U, 8 E I, 9 W O, 10 Q P, 11 T Y, 12 two rows together |
| 3. The bottom row | 13 V M, 14 C and the comma, 15 X and the full stop, 16 Z and the slash, 17 B N, 18 all the letters |
| 4. Capitals | 19 left Shift (capitals of the right hand's letters), 20 right Shift, 21 ? and : |
| 5. Digits | 22 4 5 6 7, 23 3 8 2 9, 24 1 0 |
| 6. Punctuation and signs | 25 ' " -, 26 ! ( ), 27 @ # $ % & * + =, 28 the whole keyboard |

Each lesson has one screen of explanation (which fingers, which keys, a tip, and now and then a reminder to keep
the eyes on the screen), then three or four drills: the new keys, made-up syllables, words, sentences. The written
drills use only keys taught so far, and so do the word drills, which are composed from the word list filtered to
those keys (`course_test` checks every drill of the whole course, and forty composed drills a lesson).

Not taught: `` ` ~ ^ _ [ ] { } \ | < > ``. They have fingers and stand on the drawn keyboard, but no drill asks
for them.

**Passing** a lesson takes at least 94% accuracy and the lesson's speed, which rises from 8 words a minute in
lesson 1 to 21 in lesson 28. One star for a pass, two at 97% and 5 words a minute over, three at 99% and 10 over.
A pass opens the next lesson. Earlier lessons can always be repeated.

## Typing

| | |
|---|---|
| The text | Large, in a font of one width a character, three lines at a time. The character wanted next is marked. What is typed turns green, or red where a wrong key was struck first. |
| A wrong key | Does not move on. It is counted, the mark turns red and the wanted key on the drawn keyboard shows a red line for a third of a second. |
| The figures | Speed in words a minute (five characters are a word, counted from the drill's first key), accuracy in percent, the time typed (a test: the time left). |
| The keyboard and hands | The wanted key in its finger's colour, the same colour on the finger of the drawn hand, and for a capital or a shifted sign the Shift key and the little finger of the other hand. A line under it names the finger. **View, Show keyboard and hands** hides all of it in drills. |
| Keys the tutor takes | **Escape** pauses (then **Return** goes on, **Escape** leaves the drill). Nothing else: Return, BackSpace and the arrows do nothing in a drill. |
| A pause | Is not typing time. A wait of more than ten seconds between two keys counts as ten. |

The result card shows speed, accuracy, time, the three keys missed most (each in its finger's colour) and the
stars, with **Next**, **Again** and **Lessons**. A pass (and a best speed test) gets a short burst of confetti.

**Free practice** (Course menu) is 120, 300 or 600 characters from all the keys of the lessons passed, the words
and signs chosen to favour the keys with the largest share of misses. **Speed test** runs one minute or three
from the first key.

In the lesson list the arrows move the mark and Return opens the lesson; a click does the same. On screens with
buttons Return presses the marked one and Escape goes back.

## Learners and progress

**Course, Learner...** asks who is learning: a name of 1 to 16 English letters and digits (so a name is never a
path), or a click on a learner there is. Up to eight learners. With none yet the learner is "Learner"; with
several the program starts on this screen.

Progress is one text file of the person's own, `$HOME/.config/rio/typing/progress` (`HOME` is `/root` when not
set), mode 0600, its directories 0700:

```
rio-typing-progress 1
aid 1                    the keyboard and hands are shown (0: hidden)
current Ada              the learner of the last run
learner Ada              what follows is this learner's
lesson 3 2 14            lesson 3: two stars, best 14 words a minute
test 1 31                the one-minute test: best 31 words a minute
key 102 340 12           the key of code 102 (f): 340 right, 12 wrong
```

It is read as untrusted: at most 48 KiB, never through a link, only a plain file. A line that is too long (over
63 bytes), has a number of more than eight digits or out of its bounds, or names no learner, is left out and the
rest is read. It is written to `progress.new` beside it (whatever stands under that name is removed first, never
written through) and renamed into place.

## Parts

| File | |
|---|---|
| `keyset`, `dice`, `keys`, `learner`, `stats` | A set of keys; seeded chance; a key number as its character; a learner's name; speed, accuracy, stars. |
| `fingers`, `keyboard`, `aid` | Finger and Shift of every key with the fingers' colours; the 61 keys and their places; what is lit for a character. |
| `words`, `weak`, `compose` | The word list and its filter; weights from misses and the keys missed most; a text made from both. |
| `course` | The 28 lessons: keys, explanations, drills, the speed asked for. |
| `drill`, `progress`, `confetti`, `layout` | One text being typed and its tally; the progress and its file; the burst; where things stand and how a text wraps. |
| `app` | The tutor without a window: screens, keys, presses, menu items, the clock. |
| `art`, `view` | The pictures (keyboard, hands, star, button) and the screens, drawn with the canvas. |
| `typing_main.c` | The window: fonts, menu bar, events, the progress file read and written. |

The window is drawn again only after a key, a press, or a tick of the clock (twice a second while a drill runs,
faster only during the wrong-key mark and the confetti); nothing is allocated after the start.

## Build and test

```
bazel test //userland/ui/apps/typing/...                       # every part, the screens, the adversarial cases
bazel run //userland/ui/apps/typing:view_test -- /some/folder  # the same, and each screen as a PNG there
sh userland/ui/apps/typing/build_board.sh                      # out/rio-typing for the board
./gen_binnacle.sh userland/ui/apps/typing                      # the quality gate
```

To be installed it needs a line in `userland/ui/install_board.sh`, an entry in the Menu
(`userland/ui/displayd/src/launch.c`) and `rw=/usr/bin/rio-typing` on the window areas' lines in
`userland/rootfs/etc/rio/areas.d/30-windows.conf`. It uses the fonts `/usr/share/fonts/inter/Inter-Medium.ttf`
and `/usr/share/fonts/go/Go-Mono.ttf`.
