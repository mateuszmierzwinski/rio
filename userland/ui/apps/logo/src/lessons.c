#include "lessons.h"

#include <stdio.h>

#define FIGURE(turn_, flip_) .measure = MEASURE_FIGURE, .turn = turn_, .flip = flip_, .smallest = 0.9f, .largest = 1.1f

static const struct lesson course[] = {
    {
        .title = "Hello, turtle",
        .task = "Draw one straight line that is 100 steps long.",
        .spec = {FIGURE(true, true)},
        .in = {{.say = {"Hi! I am Quill the quokka, and this is my friend the turtle. The turtle carries a pen, and it draws "
                        "a line wherever it walks.",
                        "You tell it what to do with words. Click the line under the field, type\n  forward 50\nand press "
                        "Enter. The short way to write it is fd 50.",
                        "To start again, type cs. That wipes the field clean and brings the turtle home to the middle."},
                .example = "forward 50",
                .model = "forward 100",
                .hint = {"The turtle walks when you say forward and a number.",
                         "The number is how many steps it takes. Which number makes a line of 100 steps?",
                         "Type the word forward, a space, and then the number of steps the task asks for."}},
               {.say = {"Hi! I am Quill the quokka, and this is my friend the turtle. The turtle carries a pen, and it draws "
                        "a line wherever it walks.",
                        "You tell it what to do with commands. Click the line under the field, type\n  move_turtle(50);\n"
                        "and press Enter. The number in the brackets is how many steps.",
                        "To start again, type clear_screen(); That wipes the field clean and brings the turtle home to the "
                        "middle."},
                .example = "move_turtle(50);",
                .model = "move_turtle(100);",
                .hint = {"The turtle walks when you call move_turtle with a number in its brackets.",
                         "The number is how many steps it takes. Which number makes a line of 100 steps?",
                         "Type move_turtle, then the number of steps in round brackets, then a semicolon."}}},
    },
    {
        .title = "Turning",
        .task = "Draw a corner: a line of 100 steps, a quarter turn, and another line of 100 steps.",
        .spec = {FIGURE(true, true)},
        .in = {{.say = {"The turtle can turn on the spot. right 90 turns it a quarter of a circle to the right, left 90 to "
                        "the left. The short ways are rt and lt.",
                        "Turning draws nothing. The turtle only looks a new way, and the next forward goes that way. You can "
                        "put several commands on one line."},
                .example = "right 90 forward 80",
                .model = "forward 100 right 90 forward 100",
                .hint = {"You need three commands: walk, turn, walk.", "A quarter turn is 90. Turn after the first line.",
                         "forward 100, then right 90, then one more forward of the same length."}},
               {.say = {"The turtle can turn on the spot. turn_right(90); turns it a quarter of a circle to the right, "
                        "turn_left(90); to the left.",
                        "Turning draws nothing. The turtle only looks a new way, and the next move goes that way. You can put "
                        "several commands on one line, each ending with a semicolon."},
                .example = "turn_right(90); move_turtle(80);",
                .model = "move_turtle(100); turn_right(90); move_turtle(100);",
                .hint = {"You need three commands: walk, turn, walk.", "A quarter turn is 90. Turn after the first line.",
                         "move_turtle(100); then turn_right(90); then one more move of the same length."}}},
    },
    {
        .title = "Walking backwards",
        .task = "Draw a capital letter T: a stem 100 steps tall with a bar 100 steps wide lying across its top.",
        .spec = {FIGURE(false, true)},
        .in = {{.say = {"The turtle can walk backwards without turning round: back 40, or bk 40 for short. It still draws.",
                        "That is handy when you want to go back over a line, or draw a line to both sides of where you "
                        "stand."},
                .example = "forward 80 back 40",
                .model = "forward 100 right 90 forward 50 back 100",
                .hint = {"Draw the stem first, straight up. Then the turtle stands at the top, in the middle of the bar.",
                         "Turn a quarter turn. Half of the bar lies in front of the turtle and half behind it.",
                         "After the turn: forward 50 draws one half, and one back of 100 draws the whole bar."}},
               {.say = {"The turtle can walk backwards without turning round: move_back(40); It still draws.",
                        "That is handy when you want to go back over a line, or draw a line to both sides of where you "
                        "stand."},
                .example = "move_turtle(80); move_back(40);",
                .model = "move_turtle(100); turn_right(90); move_turtle(50); move_back(100);",
                .hint = {"Draw the stem first, straight up. Then the turtle stands at the top, in the middle of the bar.",
                         "Turn a quarter turn. Half of the bar lies in front of the turtle and half behind it.",
                         "After the turn: move_turtle(50); draws one half, and one move_back of 100 draws the whole bar."}}},
    },
    {
        .title = "Pen up, pen down",
        .task = "Draw a dashed line: three dashes of 30 steps with gaps of 20 steps between them.",
        .spec = {FIGURE(true, true)},
        .in = {{.say = {"Sometimes the turtle should walk without drawing. penup lifts the pen, pendown puts it back on the "
                        "paper. Short: pu and pd.",
                        "Watch the example: a line, a jump with the pen up, and another line."},
                .example = "forward 40 penup forward 20 pendown forward 40",
                .model = "forward 30 penup forward 20 pendown forward 30 penup forward 20 pendown forward 30",
                .hint = {"A dash is a forward with the pen down. A gap is a forward with the pen up.",
                         "Dash, gap, dash, gap, dash. Lift the pen before each gap and put it down after.",
                         "forward 30 penup forward 20 pendown draws one dash and one gap. Do that twice, then one last dash."}},
               {.say = {"Sometimes the turtle should walk without drawing. pen_up(); lifts the pen, pen_down(); puts it back "
                        "on the paper.",
                        "Watch the example: a line, a jump with the pen up, and another line."},
                .example = "move_turtle(40);\npen_up(); move_turtle(20); pen_down();\nmove_turtle(40);",
                .model = "move_turtle(30); pen_up(); move_turtle(20); pen_down(); move_turtle(30); pen_up(); "
                         "move_turtle(20); pen_down(); move_turtle(30);",
                .hint = {"A dash is a move with the pen down. A gap is a move with the pen up.",
                         "Dash, gap, dash, gap, dash. Lift the pen before each gap and put it down after.",
                         "move_turtle(30); pen_up(); move_turtle(20); pen_down(); draws one dash and one gap. Do that "
                         "twice, then one last dash."}}},
    },
    {
        .title = "A square, the long way",
        .task = "Draw a square with sides of 100 steps.",
        .spec = {FIGURE(true, true)},
        .in = {{.say = {"A square has four sides of the same length and four corners. At every corner the turtle makes a "
                        "quarter turn: 90.",
                        "My example draws only two sides. Longer programs are nicer to write in the big box on the right: "
                        "type them there and press Run."},
                .example = "forward 80 right 90\nforward 80 right 90",
                .model = "forward 100 right 90 forward 100 right 90 forward 100 right 90 forward 100 right 90",
                .hint = {"One side and one corner: forward, then right. How many times does a square need that?",
                         "Four sides, four turns of 90. All sides must be the same length.",
                         "Write forward 100 right 90 once for each side of the square."}},
               {.say = {"A square has four sides of the same length and four corners. At every corner the turtle makes a "
                        "quarter turn: 90.",
                        "My example draws only two sides. Longer programs are nicer to write in the big box on the right: "
                        "type them there and press Run."},
                .example = "move_turtle(80); turn_right(90);\nmove_turtle(80); turn_right(90);",
                .model = "move_turtle(100); turn_right(90); move_turtle(100); turn_right(90); move_turtle(100); "
                         "turn_right(90); move_turtle(100); turn_right(90);",
                .hint = {"One side and one corner: a move, then a turn. How many times does a square need that?",
                         "Four sides, four turns of 90. All sides must be the same length.",
                         "Write move_turtle(100); turn_right(90); once for each side of the square."}}},
    },
    {
        .title = "Again and again",
        .task = "Draw a square with sides of 120 steps. Use a loop, so that you write the side only once.",
        .spec = {FIGURE(true, true), .needs = NEED_LOOP},
        .in = {{.say = {"Did you notice? For the square you wrote the same two commands four times. The turtle can do the "
                        "repeating for you.",
                        "repeat 4 [forward 60 right 90]\nThe number says how many times. The square brackets hold what to "
                        "do each time.",
                        "This is called a loop. Loops are a programmer's best friend: short to write, and easy to change."},
                .example = "repeat 4 [forward 60 right 90]",
                .model = "repeat 4 [forward 120 right 90]",
                .hint = {"Start from my example. What must change to make the square bigger?",
                         "Inside the brackets is one side and one corner. Only the length of the side changes.",
                         "repeat 4 and, in square brackets, a forward of the new length and a right of 90."}},
               {.say = {"Did you notice? For the square you wrote the same two commands four times. The turtle can do the "
                        "repeating for you.",
                        "for (int i = 0; i < 4; i++) { ... }\nThe loop counts i = 0, 1, 2, 3: four rounds. The curly brackets "
                        "hold what to do each round.",
                        "This is a for loop. There is a shorter one too, just for the turtle: repeat (4) { ... } does the "
                        "same."},
                .example = "for (int i = 0; i < 4; i++) {\n  move_turtle(60);\n  turn_right(90);\n}",
                .model = "for (int i = 0; i < 4; i++) { move_turtle(120); turn_right(90); }",
                .hint = {"Start from my example. What must change to make the square bigger?",
                         "Inside the curly brackets is one side and one corner. Only the length of the side changes.",
                         "The same for loop as mine, with a move_turtle of the new length inside it."}}},
    },
    {
        .title = "A triangle",
        .task = "Draw a triangle with three equal sides of 100 steps. Use a loop.",
        .spec = {FIGURE(true, true), .needs = NEED_LOOP},
        .in = {{.say = {"To walk all the way round a shape and face the same way again, the turtle turns 360 in all. A "
                        "square has four corners: 360 / 4 = 90 at each.",
                        "A triangle has three corners. So each turn is 360 / 3 = 120. My example draws a small one."},
                .example = "repeat 3 [forward 60 right 120]",
                .model = "repeat 3 [forward 100 right 120]",
                .hint = {"Three sides, three turns. The loop runs three times.",
                         "The turn is not 90 this time. All the turns together must make 360.",
                         "repeat 3 with a forward of 100 and a right of 360 / 3 in the brackets."}},
               {.say = {"To walk all the way round a shape and face the same way again, the turtle turns 360 in all. A "
                        "square has four corners: 360 / 4 = 90 at each.",
                        "A triangle has three corners. So each turn is 360 / 3 = 120. My example draws a small one."},
                .example = "for (int i = 0; i < 3; i++) {\n  move_turtle(60);\n  turn_right(120);\n}",
                .model = "for (int i = 0; i < 3; i++) { move_turtle(100); turn_right(120); }",
                .hint = {"Three sides, three turns. The loop runs three times.",
                         "The turn is not 90 this time. All the turns together must make 360.",
                         "A for loop that runs while i < 3, with a move of 100 and a turn of 360 / 3 inside."}}},
    },
    {
        .title = "A rectangle",
        .task = "Draw a rectangle with two sides of 60 steps and two sides of 120 steps.",
        .spec = {FIGURE(true, true)},
        .in = {{.say = {"A rectangle is like a square, but two of its sides are longer. Its corners are still quarter turns.",
                        "Look at my example: one short side and one long side, done twice. A loop can hold more than two "
                        "commands."},
                .example = "repeat 2 [forward 50 right 90 forward 150 right 90]",
                .model = "repeat 2 [forward 60 right 90 forward 120 right 90]",
                .hint = {"A rectangle is short side, long side, short side, long side.",
                         "Half of the rectangle is a short side, a turn, a long side and a turn. Do that half twice.",
                         "My example has the right shape of program. Change its two lengths to 60 and 120."}},
               {.say = {"A rectangle is like a square, but two of its sides are longer. Its corners are still quarter turns.",
                        "Look at my example: one short side and one long side, done twice. A loop can hold more than two "
                        "commands."},
                .example = "for (int i = 0; i < 2; i++) {\n  move_turtle(50); turn_right(90);\n  move_turtle(150); "
                           "turn_right(90);\n}",
                .model = "for (int i = 0; i < 2; i++) { move_turtle(60); turn_right(90); move_turtle(120); turn_right(90); }",
                .hint = {"A rectangle is short side, long side, short side, long side.",
                         "Half of the rectangle is a short side, a turn, a long side and a turn. Do that half twice.",
                         "My example has the right shape of program. Change its two lengths to 60 and 120."}}},
    },
    {
        .title = "A staircase",
        .task = "Draw a staircase with 5 steps. Each step goes 30 up and 30 across. Use a loop.",
        .spec = {FIGURE(true, true), .needs = NEED_LOOP},
        .in = {{.say = {"Turns do not always go the same way. For one stair step the turtle walks up, turns right, walks "
                        "across, and turns left again to face up.",
                        "Because it faces up again at the end, the next step fits right on top. That is the trick of a "
                        "staircase."},
                .example = "repeat 3 [forward 20 right 90 forward 20 left 90]",
                .model = "repeat 5 [forward 30 right 90 forward 30 left 90]",
                .hint = {"One stair step is four commands: up, turn, across, turn back.",
                         "The loop runs once for every stair step. How many does the task ask for?",
                         "Like my example, with 5 rounds and both forward commands 30 long."}},
               {.say = {"Turns do not always go the same way. For one stair step the turtle walks up, turns right, walks "
                        "across, and turns left again to face up.",
                        "Because it faces up again at the end, the next step fits right on top. That is the trick of a "
                        "staircase."},
                .example = "for (int i = 0; i < 3; i++) {\n  move_turtle(20); turn_right(90);\n  move_turtle(20); "
                           "turn_left(90);\n}",
                .model = "for (int i = 0; i < 5; i++) { move_turtle(30); turn_right(90); move_turtle(30); turn_left(90); }",
                .hint = {"One stair step is four commands: up, turn, across, turn back.",
                         "The loop runs once for every stair step. How many does the task ask for?",
                         "Like my example, with 5 rounds and both moves 30 long."}}},
    },
    {
        .title = "A star",
        .task = "Draw a star with five points, made of five lines of 150 steps. Use a loop.",
        .spec = {FIGURE(true, true), .needs = NEED_LOOP},
        .in = {{.say = {"A star with five points is five straight lines. At each point the turtle turns sharply: 144.",
                        "Five turns of 144 make 720. That is twice 360: the turtle spins round two times while it draws the "
                        "star. Count along!"},
                .example = "repeat 5 [forward 80 right 144]",
                .model = "repeat 5 [forward 150 right 144]",
                .hint = {"A star is drawn just like a square or a triangle: a line and a turn, in a loop.",
                         "Five lines, and a turn of 144 after each.", "My example draws a small star. Make its lines 150 long."}},
               {.say = {"A star with five points is five straight lines. At each point the turtle turns sharply: 144.",
                        "Five turns of 144 make 720. That is twice 360: the turtle spins round two times while it draws the "
                        "star. Count along!"},
                .example = "for (int i = 0; i < 5; i++) {\n  move_turtle(80);\n  turn_right(144);\n}",
                .model = "for (int i = 0; i < 5; i++) { move_turtle(150); turn_right(144); }",
                .hint = {"A star is drawn just like a square or a triangle: a line and a turn, in a loop.",
                         "Five lines, and a turn of 144 after each.", "My example draws a small star. Make its lines 150 long."}}},
    },
    {
        .title = "A circle",
        .task = "Draw a smaller circle than mine: 36 steps of 5, with a turn of 10 after each step. Use a loop.",
        .spec = {.measure = MEASURE_CIRCLE, .smallest = 20.0f, .largest = 40.0f, .needs = NEED_LOOP},
        .in = {{.say = {"The turtle can only draw straight lines. But many tiny lines with tiny turns between them look "
                        "round!",
                        "repeat 360 [forward 1 right 1]\nOne small step and a turn of 1, done 360 times. Set the speed to "
                        "Fast before you run it.",
                        "Why is it a circle? The turns add up to 360: once all the way round. Just like the square (4 times "
                        "90) and the triangle (3 times 120)."},
                .example = "repeat 360 [forward 1 right 1]",
                .model = "repeat 36 [forward 5 right 10]",
                .hint = {"A circle is a loop of a small step and a small turn.",
                         "The number of rounds times the turn must be 360. 36 rounds need a turn of 10.",
                         "repeat 36 with a forward of 5 and a right of 10 in the brackets."}},
               {.say = {"The turtle can only draw straight lines. But many tiny lines with tiny turns between them look "
                        "round!",
                        "My example takes one small step and a turn of 1, and does that 360 times. Set the speed to Fast "
                        "before you run it.",
                        "Why is it a circle? The turns add up to 360: once all the way round. Just like the square (4 times "
                        "90) and the triangle (3 times 120)."},
                .example = "for (int i = 0; i < 360; i++) {\n  move_turtle(1);\n  turn_right(1);\n}",
                .model = "for (int i = 0; i < 36; i++) { move_turtle(5); turn_right(10); }",
                .hint = {"A circle is a loop of a small step and a small turn.",
                         "The number of rounds times the turn must be 360. 36 rounds need a turn of 10.",
                         "A for loop that runs while i < 36, with a move of 5 and a turn of 10 inside."}}},
    },
    {
        .title = "A house",
        .task = "Draw a house: a square with sides of 100 for the walls, and on top of it a triangle with sides of 100 for "
                "the roof.",
        .spec = {FIGURE(false, true)},
        .in = {{.say = {"Big pictures are made of small shapes. A house is a square with a triangle on top.",
                        "The hard part is getting from one shape to the next. My example draws the walls, walks up the left "
                        "wall and turns 30 to the right.",
                        "Now the turtle looks along the roof. From here a triangle that turns right fits exactly on the "
                        "walls."},
                .example = "repeat 4 [forward 80 right 90]\nforward 80 right 30",
                .model = "repeat 4 [forward 100 right 90] forward 100 right 30 repeat 3 [forward 100 right 120]",
                .hint = {"Three parts: the square, the walk to the roof's corner, the triangle.",
                         "After the square the turtle is back at the start, facing up. Walk up one wall and turn right 30.",
                         "After my example's two lines, add the triangle loop you know: three sides, turns of 120. Use 100 "
                         "for every length."}},
               {.say = {"Big pictures are made of small shapes. A house is a square with a triangle on top.",
                        "The hard part is getting from one shape to the next. My example draws the walls, walks up the left "
                        "wall and turns 30 to the right.",
                        "Now the turtle looks along the roof. From here a triangle that turns right fits exactly on the "
                        "walls."},
                .example = "for (int i = 0; i < 4; i++) {\n  move_turtle(80); turn_right(90);\n}\nmove_turtle(80);\n"
                           "turn_right(30);",
                .model = "for (int i = 0; i < 4; i++) { move_turtle(100); turn_right(90); } move_turtle(100); "
                         "turn_right(30); for (int i = 0; i < 3; i++) { move_turtle(100); turn_right(120); }",
                .hint = {"Three parts: the square, the walk to the roof's corner, the triangle.",
                         "After the square the turtle is back at the start, facing up. Walk up one wall and turn right 30.",
                         "After my example's lines, add the triangle loop you know: three sides, turns of 120. Use 100 for "
                         "every length."}}},
    },
    {
        .title = "Teach the turtle a word",
        .task = "Teach the turtle to draw a square with sides of 100 under the name square. Then use your new command to "
                "draw one.",
        .spec = {FIGURE(true, true), .needs = NEED_OWN_WORD, .named = "square"},
        .in = {{.say = {"You can teach the turtle new words! Begin with to and the new name, write what it should do, and "
                        "finish with end.",
                        "My example teaches the word triangle. The last line uses it. Once the turtle knows a word, you can "
                        "also type it in the line under the field.",
                        "A word of your own is called a procedure. Good names make programs easy to read."},
                .example = "to triangle\n  repeat 3 [forward 80 right 120]\nend\n\ntriangle",
                .model = "to square\n  repeat 4 [forward 100 right 90]\nend\nsquare",
                .hint = {"Three parts: to square, then the commands that draw a square, then end.",
                         "Teaching alone draws nothing. After end, write the new word on a line of its own.",
                         "Like my example, but the name is square and inside is the loop that draws a square of 100."}},
               {.say = {"You can teach the turtle new commands! Write void, a name and () and put what it should do "
                        "between curly brackets.",
                        "My example teaches triangle. The last line calls it. Once the turtle knows it, you can also type "
                        "triangle(); in the line under the field.",
                        "A command of your own is called a function. Good names make programs easy to read."},
                .example = "void triangle() {\n  for (int i = 0; i < 3; i++) {\n    move_turtle(80);\n    turn_right(120);\n"
                           "  }\n}\n\ntriangle();",
                .model = "void square() { for (int i = 0; i < 4; i++) { move_turtle(100); turn_right(90); } }\nsquare();",
                .hint = {"Two parts: void square() { ... } with the commands that draw a square, then a call.",
                         "Writing the function alone draws nothing. After its last }, call it: the name, () and a semicolon.",
                         "Like my example, but the name is square and inside is the loop that draws a square of 100."}}},
    },
    {
        .title = "Words that take a number",
        .task = "Give square an input for its size. Use it three times from the same corner, with sizes 40, 80 and 120.",
        .spec = {FIGURE(true, true), .needs = NEED_OWN_WORD | NEED_INPUT, .named = "square"},
        .in = {{.say = {"forward needs a number: forward 50. Your own words can take a number too! Write a name with a colon "
                        "after the word's name: to triangle :size",
                        "Inside the word, :size stands for whatever number comes with it. triangle 50 draws a small one, "
                        "triangle 100 a big one."},
                .example = "to triangle :size\n  repeat 3 [forward :size right 120]\nend\n\ntriangle 50\ntriangle 100",
                .model = "to square :size\n  repeat 4 [forward :size right 90]\nend\nsquare 40 square 80 square 120",
                .hint = {"The first line becomes to square :size.", "Inside, the side is no longer 100. It is forward :size.",
                         "After end, use the word three times, each with its own number: 40, then 80, then 120."}},
               {.say = {"move_turtle needs a number: move_turtle(50); Your own functions can take a number too! Name it in "
                        "the brackets: void triangle(int size)",
                        "Inside the function, size stands for whatever number is passed in. triangle(50); draws a small "
                        "one, triangle(100); a big one."},
                .example = "void triangle(int size) {\n  for (int i = 0; i < 3; i++) {\n    move_turtle(size);\n    "
                           "turn_right(120);\n  }\n}\n\ntriangle(50);\ntriangle(100);",
                .model = "void square(int size) { for (int i = 0; i < 4; i++) { move_turtle(size); turn_right(90); } }\n"
                         "square(40); square(80); square(120);",
                .hint = {"The first line becomes void square(int size).", "Inside, the side is no longer 100. It is size.",
                         "After the function, call it three times, each with its own number: 40, then 80, then 120."}}},
    },
    {
        .title = "A street of houses",
        .task = "Draw a street: three houses of size 50 in a row, each one starting 80 steps to the right of the one "
                "before. Write a command of your own for the house.",
        .spec = {FIGURE(false, false), .needs = NEED_OWN_WORD},
        .in = {{.say = {"Your own words can do big jobs. My example teaches house :size, and makes sure the turtle ends "
                        "where it began, facing up.",
                        "That makes the next step easy: lift the pen, walk to the right, put the pen down, and draw the "
                        "next house.\n  penup right 90 forward 80 left 90 pendown"},
                .example = "to house :size\n  repeat 4 [forward :size right 90]\n  forward :size right 30\n  repeat 3 "
                           "[forward :size right 120]\n  left 30 back :size\nend\n\nhouse 60",
                .model = "to house :size\n repeat 4 [forward :size right 90]\n forward :size right 30\n repeat 3 [forward "
                         ":size right 120]\n left 30 back :size\nend\nrepeat 3 [house 50 penup right 90 forward 80 left 90 "
                         "pendown]",
                .hint = {"Keep my house word. Only the last line, where the houses are drawn, changes.",
                         "One house and one walk to the right is one round. A street of three is that round three times.",
                         "A loop of 3 around: house 50, then the pen-up walk of 80 to the right from my second bubble."}},
               {.say = {"Your own functions can do big jobs. My example writes house(size), and makes sure the turtle ends "
                        "where it began, facing up.",
                        "That makes the next step easy: lift the pen, walk to the right, put the pen down, and draw the "
                        "next house.\n  pen_up(); turn_right(90); move_turtle(80);\n  turn_left(90); pen_down();"},
                .example = "void house(int size) {\n  repeat (4) { move_turtle(size); turn_right(90); }\n"
                           "  move_turtle(size); turn_right(30);\n  repeat (3) { move_turtle(size); "
                           "turn_right(120); }\n  turn_left(30); move_back(size);\n}\n\nhouse(60);",
                .model = "void house(int size) { for (int i = 0; i < 4; i++) { move_turtle(size); turn_right(90); } "
                         "move_turtle(size); turn_right(30); for (int i = 0; i < 3; i++) { move_turtle(size); "
                         "turn_right(120); } turn_left(30); move_back(size); }\n"
                         "for (int n = 0; n < 3; n++) { house(50); pen_up(); turn_right(90); move_turtle(80); turn_left(90); "
                         "pen_down(); }",
                .hint = {"Keep my house function. Only the last line, where the houses are drawn, changes.",
                         "One house and one walk to the right is one round. A street of three is that round three times.",
                         "A loop of 3 around: house(50); then the pen-up walk of 80 to the right from my second bubble."}}},
    },
    {
        .title = "Colours",
        .task = "Draw a square with sides of 100 in which every side has a different colour.",
        .spec = {FIGURE(true, true), .colours = 4},
        .in = {{.say = {"Time for colour! setpencolor \"red changes the pen (short: setpc). Try red, blue, green, yellow, "
                        "orange, purple, pink, brown, cyan and black.",
                        "Colours have numbers too, from 0 to 15. And inside repeat the word repcount tells which round it "
                        "is: 1, 2, 3 ...",
                        "So setpc repcount picks a new colour in every round. setpensize 4 makes the line thicker."},
                .example = "setpensize 4\nsetpc \"red forward 60\nright 90\nsetpc \"blue forward 60",
                .model = "repeat 4 [setpc repcount forward 100 right 90]",
                .hint = {"Change the pen colour before each side.",
                         "You can write four sides with four colour names. Or use a loop and a colour number that changes.",
                         "In a repeat of 4, put setpc repcount in front of the side and the turn."}},
               {.say = {"Time for colour! set_pen_color(RED); changes the pen. Try RED, BLUE, GREEN, YELLOW, ORANGE, PURPLE, "
                        "PINK, BROWN, CYAN and BLACK.",
                        "Colours have numbers too, from 0 to 15. In a for loop, i changes every round: 0, 1, 2, 3 ...",
                        "So set_pen_color(i + 1); picks a new colour in every round. set_pen_size(4); makes the line "
                        "thicker."},
                .example = "set_pen_size(4);\nset_pen_color(RED); move_turtle(60);\nturn_right(90);\nset_pen_color(BLUE); "
                           "move_turtle(60);",
                .model = "for (int i = 0; i < 4; i++) { set_pen_color(i + 1); move_turtle(100); turn_right(90); }",
                .hint = {"Change the pen colour before each side.",
                         "You can write four sides with four colour names. Or use a loop and a colour number that changes.",
                         "In a for loop of 4 rounds, put set_pen_color(i + 1); in front of the side and the turn."}}},
    },
    {
        .title = "A flower of circles",
        .task = "Draw a flower of 6 circles. Each circle is 36 steps of 10 with a turn of 10; after each circle the turtle "
                "turns 60. Use a command of your own for the circle.",
        .spec = {FIGURE(false, true), .needs = NEED_OWN_WORD | NEED_LOOP},
        .in = {{.say = {"A circle ends where it began, with the turtle facing the same way. So you can draw a circle, turn "
                        "a little, and draw the next.",
                        "My example teaches the word circle and draws three small ones with a turn of 120 between them. "
                        "Three times 120 is 360: all the way round.",
                        "Set the speed to Fast. Flowers take many steps."},
                .example = "to circle\n  repeat 36 [forward 5 right 10]\nend\n\nrepeat 3 [circle right 120]",
                .model = "to circle\n repeat 36 [forward 10 right 10]\nend\nrepeat 6 [circle right 60]",
                .hint = {"Two changes to my example: bigger circles, and more of them.",
                         "Six circles must share one full turn: 360 / 6 = 60 after each.",
                         "In circle, make the step 10. In the last line, 6 rounds with a turn of 60."}},
               {.say = {"A circle ends where it began, with the turtle facing the same way. So you can draw a circle, turn "
                        "a little, and draw the next.",
                        "My example writes the function circle and draws three small ones with a turn of 120 between them. "
                        "Three times 120 is 360: all the way round.",
                        "Set the speed to Fast. Flowers take many steps."},
                .example = "void circle() {\n  repeat (36) { move_turtle(5); turn_right(10); }\n}\n\n"
                           "repeat (3) {\n  circle();\n  turn_right(120);\n}",
                .model = "void circle() { for (int i = 0; i < 36; i++) { move_turtle(10); turn_right(10); } }\n"
                         "for (int n = 0; n < 6; n++) { circle(); turn_right(60); }",
                .hint = {"Two changes to my example: bigger circles, and more of them.",
                         "Six circles must share one full turn: 360 / 6 = 60 after each.",
                         "In circle, make the step 10. In the last loop, 6 rounds with a turn of 60."}}},
    },
    {
        .title = "A number with a name",
        .task = "Draw a square spiral of 20 lines with a quarter turn after each. The first line is 10 long and every next "
                "line is 10 longer. Keep the length under a name and let it grow in a loop.",
        .spec = {FIGURE(true, true), .needs = NEED_VALUE | NEED_LOOP},
        .in = {{.say = {"The turtle can remember a number under a name. make \"side 20 stores 20 under the name side. "
                        "Later, :side gives the number back.",
                        "A stored number can change: make \"side :side + 20 takes what is there, adds 20, and stores that. "
                        "The name stays, the number grows.",
                        "A name like this is called a variable. In my example every line is longer than the one before."},
                .example = "make \"side 20\nrepeat 4 [\n  forward :side right 90\n  make \"side :side + 20\n]",
                .model = "make \"side 10\nrepeat 20 [forward :side right 90 make \"side :side + 10]",
                .hint = {"My example is a spiral with only four lines. Yours needs more lines and smaller steps.",
                         "Start the length at 10. In every round, draw, turn, and make the length 10 longer.",
                         "Three numbers change in my example: the first length, how many rounds, and how much is added."}},
               {.say = {"The turtle can remember a number under a name. int side = 20; makes a whole number called side. "
                        "Use float for numbers with a point, like 2.5.",
                        "A stored number can change: side += 20; adds 20 to it. side = side + 20; does the same. The name "
                        "stays, the number grows.",
                        "A name like this is called a variable. In my example every line is longer than the one before."},
                .example = "int side = 20;\nfor (int i = 0; i < 4; i++) {\n  move_turtle(side);\n  turn_right(90);\n  side "
                           "+= 20;\n}",
                .model = "int side = 10;\nfor (int i = 0; i < 20; i++) { move_turtle(side); turn_right(90); side += 10; }",
                .hint = {"My example is a spiral with only four lines. Yours needs more lines and smaller steps.",
                         "Start the length at 10. In every round, draw, turn, and make the length 10 longer.",
                         "Three numbers change in my example: the first length, how many rounds, and how much is added."}}},
    },
    {
        .title = "Let the turtle do the sums",
        .task = "Draw a hexagon (a shape with 6 equal sides) with sides of 80. Use a command of your own that takes the "
                "number of sides.",
        .spec = {FIGURE(true, true), .needs = NEED_OWN_WORD | NEED_INPUT},
        .in = {{.say = {"The turtle can calculate with + - * and /. Try print 360 / 5 in the line under the field. The "
                        "answer shows up in the log.",
                        "Remember: the turns of a closed shape add up to 360. So a shape with :n sides turns 360 / :n at "
                        "each corner. One word can draw them all!"},
                .example = "to polygon :n\n  repeat :n [forward 60 right 360 / :n]\nend\n\npolygon 5",
                .model = "to polygon :n\n repeat :n [forward 80 right 360 / :n]\nend\npolygon 6",
                .hint = {"My polygon word already draws any shape. What does the task change?",
                         "The sides must be 80 long, and there must be six of them.",
                         "Change the 60 inside polygon to 80, and use the word with 6."}},
               {.say = {"The turtle can calculate with + - * / and % (the rest of a division). Try print(360 / 5); in the "
                        "line under the field.",
                        "Careful: with whole numbers, 7 / 2 is 3. Write 7.0 / 2 to keep the half. A shape with n sides turns "
                        "360.0 / n at each corner."},
                .example = "void polygon(int n) {\n  for (int i = 0; i < n; i++) {\n    move_turtle(60);\n    "
                           "turn_right(360.0 / n);\n  }\n}\n\npolygon(5);",
                .model = "void polygon(int n) { for (int i = 0; i < n; i++) { move_turtle(80); turn_right(360.0 / n); } }\n"
                         "polygon(6);",
                .hint = {"My polygon function already draws any shape. What does the task change?",
                         "The sides must be 80 long, and there must be six of them.",
                         "Change the 60 inside polygon to 80, and call it with 6."}}},
    },
    {
        .title = "A tree that grows itself",
        .task = "Grow a tree of your own: change my numbers (the size, the angles, the 0.7) until you like it. It needs at "
                "least 30 branches, and a command that uses itself.",
        .spec = {.measure = MEASURE_LINES, .smallest = 30.0f, .needs = NEED_OWN_WORD | NEED_RECURSION, .own = true},
        .in = {{.say = {"Here is the best trick of all. A word can use itself! My tree draws a trunk, and then two smaller "
                        "trees for its branches.",
                        "Each smaller tree does the same again. It must know when to stop: if :size < 10 [stop] means twigs "
                        "shorter than 10 are not drawn.",
                        "A word that uses itself is called recursive. You made it to the last lesson. I am so proud of you!"},
                .example = "to tree :size\n  if :size < 10 [stop]\n  forward :size\n  left 30 tree :size * 0.7\n  right 60 "
                           "tree :size * 0.7\n  left 30 back :size\nend\n\ntree 60",
                .model = "to tree :size\n if :size < 8 [stop]\n forward :size\n left 25 tree :size * 0.75\n right 50 tree "
                         ":size * 0.75\n left 25 back :size\nend\ntree 55",
                .hint = {"Run my example first, then change one number and run it again. What happened?",
                         "A bigger first size or a bigger 0.7 gives more branches. Other angles give another shape.",
                         "Keep the lines if ... [stop] and back :size. Without them the tree never ends or the turtle gets "
                         "lost."}},
               {.say = {"Here is the best trick of all. A function can call itself! My tree draws a trunk, and then two "
                        "smaller trees for its branches.",
                        "Each smaller tree does the same again. It must know when to stop: if (size < 10) { return; } means "
                        "twigs shorter than 10 are not drawn.",
                        "A function that calls itself is called recursive. You made it to the last lesson of this part. I am "
                        "so proud of you!"},
                .example = "void tree(float size) {\n  if (size < 10) { return; }\n  move_turtle(size);\n  turn_left(30); "
                           "tree(size * 0.7);\n  turn_right(60); tree(size * 0.7);\n  turn_left(30); move_back(size);\n}\n\n"
                           "tree(60);",
                .model = "void tree(float size) { if (size < 8) { return; } move_turtle(size); turn_left(25); tree(size * "
                         "0.75); turn_right(50); tree(size * 0.75); turn_left(25); move_back(size); }\ntree(55);",
                .hint = {"Run my example first, then change one number and run it again. What happened?",
                         "A bigger first size or a bigger 0.7 gives more branches. Other angles give another shape.",
                         "Keep the lines if (...) { return; } and move_back(size); Without them the tree never ends or the "
                         "turtle gets lost."}}},
    },
    {
        .title = "As long as it is true",
        .task = "Draw a square spiral that stops by itself: begin with a line of 10, turn 90 after each line, make every "
                "next line 10 longer, and go on only while the line is not longer than 150. Use while.",
        .spec = {FIGURE(true, true), .needs = NEED_WHILE | NEED_VALUE},
        .in = {{.say = {NULL}},
               {.say = {"A for loop counts its rounds. Sometimes you do not know how many rounds you need. You only know "
                        "when to stop.",
                        "while (side < 60) { ... } does its rounds as long as side is smaller than 60. Something inside must "
                        "change side, or the loop never ends!",
                        "If that happens, press Stop. Every programmer writes an endless loop now and then."},
                .example = "float side = 5;\nwhile (side < 60) {\n  move_turtle(side);\n  turn_right(90);\n  side += 5;\n}",
                .model = "int side = 10;\nwhile (side <= 150) { move_turtle(side); turn_right(90); side += 10; }",
                .hint = {"My example is nearly it. Which numbers does the task change?",
                         "Start at 10 and add 10 each round. The loop goes on while side is at most 150.",
                         "The test in the round brackets is side <= 150 (smaller than or equal)."}}},
    },
};

#define COURSE (sizeof course / sizeof course[0])
#define C_ONLY 1u /* lessons at the end that only the C-like course has */

_Static_assert(COURSE <= LESSONS_MAX, "the progress file keeps LESSONS_MAX lessons");

static const struct gallery_piece gallery[GALLERY_COUNT] = {
    {"Rainbow spiral",
     {"cs\nmake \"n 1\nrepeat 150 [\n  setpc 1 + repcount / 12\n  forward :n right 59\n  make \"n :n + 1.5\n]",
      "clear_screen();\nfloat n = 1;\nfor (int i = 0; i < 150; i++) {\n  set_pen_color(1 + i / 12);\n  move_turtle(n);\n  "
      "turn_right(59);\n  n += 1.5;\n}"}},
    {"Snowflake",
     {"to side :len :depth\n  if :depth = 0 [forward :len stop]\n  side :len / 3 :depth - 1\n  left 60\n  side :len / 3 "
      ":depth - 1\n  right 120\n  side :len / 3 :depth - 1\n  left 60\n  side :len / 3 :depth - 1\nend\n\ncs\npenup setxy "
      "-120 70 pendown\nright 90\nsetpc \"blue\nrepeat 3 [side 240 3 right 120]",
      "void side(float len, int depth) {\n  if (depth == 0) { move_turtle(len); return; }\n  side(len / 3, depth - 1);\n  "
      "turn_left(60);\n  side(len / 3, depth - 1);\n  turn_right(120);\n  side(len / 3, depth - 1);\n  turn_left(60);\n  "
      "side(len / 3, depth - 1);\n}\n\nclear_screen();\npen_up(); set_position(-120, 70); pen_down();\nturn_right(90);\n"
      "set_pen_color(BLUE);\nfor (int i = 0; i < 3; i++) {\n  side(240, 3);\n  turn_right(120);\n}"}},
    {"Wheel of squares",
     {"cs\nrepeat 36 [\n  setpc 1 + repcount / 3\n  repeat 4 [forward 90 right 90]\n  right 10\n]",
      "clear_screen();\nfor (int i = 0; i < 36; i++) {\n  set_pen_color(1 + i / 3);\n  for (int k = 0; k < 4; k++) {\n    "
      "move_turtle(90);\n    turn_right(90);\n  }\n  turn_right(10);\n}"}},
    {"Fireworks",
     {"cs\nsetpensize 2\nrepeat 60 [\n  setpc 1 + random 14\n  make \"len 40 + random 140\n  forward :len back :len\n  "
      "right 6\n]",
      "clear_screen();\nset_pen_size(2);\nfor (int i = 0; i < 60; i++) {\n  set_pen_color(1 + random(14));\n  int len = 40 "
      "+ random(140);\n  move_turtle(len);\n  move_back(len);\n  turn_right(6);\n}"}},
};

uint32_t lessons_count(enum logo_style style) {
    return style == STYLE_C ? (uint32_t)COURSE : (uint32_t)COURSE - C_ONLY;
}

const struct lesson *lessons_get(enum logo_style style, uint32_t index) {
    return index < lessons_count(style) ? &course[index] : NULL;
}

const struct gallery_piece *lessons_gallery(uint32_t index) {
    return index < GALLERY_COUNT ? &gallery[index] : NULL;
}

static const char *const praise[] = {"Well done! That is exactly it.", "Yes! You did it. Great work!",
                                     "Perfect! The turtle is proud of you, and so am I."};

/* What is said to each verdict; %u %u are what was counted and what is asked, %s the name asked for. */
static const char *const said[CHECK_VERDICTS] = {
    [CHECK_EMPTY] = "The field is empty. Tell the turtle what to draw, then ask me again!",
    [CHECK_TOO_MUCH] = "There are too many lines on the field for me to check. Clear the field and draw it once more.",
    [CHECK_TOO_SMALL] = "The shape is right, but it is too small. Look at the sizes in the task.",
    [CHECK_TOO_BIG] = "The shape is right, but it is too big. Look at the sizes in the task.",
    [CHECK_OPEN] = "Almost! The last side does not meet the first. How far should the turtle turn each time?",
    [CHECK_TOO_FEW_LINES] = "I count %u lines, but the picture needs %u. Something is still missing.",
    [CHECK_TOO_MANY_LINES] = "I count %u lines, but the picture needs only %u. Clear the field and draw it again.",
    [CHECK_WRONG_SHAPE] = "The number of lines is right, but the picture is not. Check how long each line is and how far "
                          "the turtle turns.",
    [CHECK_NOT_ROUND] = "That is not round enough for a circle. Take many small steps with a small turn after each.",
    [CHECK_NEEDS_LOOP] = "The picture is right! Now draw it with a loop, so that you write each part only once.",
    [CHECK_NEEDS_OWN_WORD] = "The picture is right! Now teach the turtle a command of your own for it, and use that command.",
    [CHECK_NEEDS_NAMED] = "The picture is right! But the task asks for a command of your own named %s.",
    [CHECK_NEEDS_INPUT] = "The picture is right! Now give your command an input, so that one command can draw every size.",
    [CHECK_NEEDS_RECURSION] = "Nice picture! Now make it with a command that uses itself.",
    [CHECK_NEEDS_VALUE] = "The picture is right! Now keep the length under a name and let it change.",
    [CHECK_NEEDS_WHILE] = "The picture is right! Now draw it with a while loop that stops by itself.",
    [CHECK_NEEDS_COLOURS] = "The shape is right! I see %u colours, and the task asks for %u.",
    [CHECK_NOT_YOUR_OWN] = "That is my tree! Change some of the numbers and grow one of your own.",
};

void lessons_say_verdict(const struct check_result *result, const struct lesson *lesson, enum logo_style style, char *out,
                         uint32_t room) {
    const char *words = result->verdict < CHECK_VERDICTS ? said[result->verdict] : NULL;
    (void)style;
    if (room == 0) {
        return;
    }
    if (result->verdict == CHECK_RIGHT || words == NULL) {
        snprintf(out, room, "%s", praise[(result->have + result->want) % 3u]);
    } else if (result->verdict == CHECK_NEEDS_NAMED) {
        snprintf(out, room, words, lesson != NULL && lesson->spec.named != NULL ? lesson->spec.named : "");
    } else if (result->verdict == CHECK_TOO_FEW_LINES || result->verdict == CHECK_TOO_MANY_LINES ||
               result->verdict == CHECK_NEEDS_COLOURS) {
        snprintf(out, room, words, (unsigned)result->have, (unsigned)result->want);
    } else {
        snprintf(out, room, "%s", words);
    }
}
