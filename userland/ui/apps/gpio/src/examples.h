/* examples — the sketches the GPIO Manager offers to start from. */
#ifndef RIO_GPIO_EXAMPLES_H
#define RIO_GPIO_EXAMPLES_H

#define EXAMPLE_BLINK \
    "-- Blink: GPIO44 (header position 40) on for half a second, off for half a second.\n" \
    "-- Put an LED and a 330 ohm resistor between position 40 and a ground (position 39).\n" \
    "led = 44\n" \
    "\n" \
    "function init()\n" \
    "  pinMode(led, OUTPUT)\n" \
    "  print(\"blinking GPIO\" .. led)\n" \
    "end\n" \
    "\n" \
    "function loop()\n" \
    "  digitalWrite(led, HIGH)\n" \
    "  delay(500)\n" \
    "  digitalWrite(led, LOW)\n" \
    "  delay(500)\n" \
    "end\n"

#define EXAMPLE_BUTTON \
    "-- Button: GPIO61 (position 38) is read, GPIO44 (position 40) follows it.\n" \
    "button, led = 61, 44\n" \
    "was = -1\n" \
    "\n" \
    "function init()\n" \
    "  pinMode(button, INPUT)\n" \
    "  pinMode(led, OUTPUT)\n" \
    "end\n" \
    "\n" \
    "function loop()\n" \
    "  local now = digitalRead(button)\n" \
    "  digitalWrite(led, now)\n" \
    "  if now ~= was then\n" \
    "    print(\"the button reads\", now, \"at\", millis(), \"ms\")\n" \
    "    was = now\n" \
    "  end\n" \
    "  delay(10)\n" \
    "end\n"

#define EXAMPLE_SERIAL \
    "-- Serial: \"RIO\" sent again and again on GPIO44 at 100 baud (8 bits, no parity, 1 stop).\n" \
    "-- System Settings > GPIO can listen to it: choose position 40 and a speed of 100.\n" \
    "pad, bit = 44, 10\n" \
    "\n" \
    "function send(byte)\n" \
    "  digitalWrite(pad, LOW) delay(bit)\n" \
    "  for i = 0, 7 do\n" \
    "    digitalWrite(pad, (byte >> i) & 1) delay(bit)\n" \
    "  end\n" \
    "  digitalWrite(pad, HIGH) delay(bit)\n" \
    "end\n" \
    "\n" \
    "function init()\n" \
    "  pinMode(pad, OUTPUT)\n" \
    "  digitalWrite(pad, HIGH)\n" \
    "  delay(200)\n" \
    "end\n" \
    "\n" \
    "function loop()\n" \
    "  for c in (\"RIO\\n\"):gmatch(\".\") do send(c:byte()) end\n" \
    "  print(\"sent RIO at\", millis(), \"ms\")\n" \
    "  delay(100)\n" \
    "end\n"

#endif
