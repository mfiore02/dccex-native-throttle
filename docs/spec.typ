// dccex-native-throttle — specification
// Compile: typst compile docs/spec.typ   (or: typst watch docs/spec.typ)

#set document(title: "dccex-native-throttle specification", author: "Mike Fiore")
#set page(paper: "us-letter", margin: (x: 2.2cm, y: 2.2cm), numbering: "1")
#set text(size: 10.5pt)
#set heading(numbering: "1.1")
#set par(justify: true)
#show raw.where(block: false): box.with(fill: luma(240), inset: (x: 2pt, y: 0pt), outset: (y: 2pt), radius: 2pt)
#show raw.where(block: true): block.with(fill: luma(245), inset: 8pt, radius: 4pt, width: 100%)
#show table.cell.where(y: 0): strong

#let open(body) = block(fill: rgb("#faeeda"), inset: 8pt, radius: 4pt, width: 100%)[*Open question.* #body]
#let decision(body) = block(fill: rgb("#e1f5ee"), inset: 8pt, radius: 4pt, width: 100%)[*Proposed.* #body]

#align(center)[
  #text(size: 20pt, weight: "bold")[dccex-native-throttle]
  #v(-6pt)
  #text(size: 12pt)[A handheld throttle for DCC-EX, and the shared core it is built on]
  #v(2pt)
  #text(size: 10pt, fill: luma(90))[Specification · Draft 0.1 · 27 November 2026]
]

#outline(depth: 2, indent: auto)
#pagebreak()

= Purpose and scope

This repository builds a WiFi handheld throttle for DCC-EX layouts, speaking the DCC-EX native protocol through `libdccex`. It holds everything for the throttle: the behavior, the firmware, the electronics and the enclosure.

The throttle has physical controls for two trains at once, one set per *cab*. It is not limited to two trains: a loco can be swapped out of a cab and keeps running, so one throttle can run more trains than it has cabs, taking direct control of any of them by assigning it to a cab again.

The behavior lives in a *core* that knows nothing about hardware. Several *products* are built from the same core:

- *CLI*: runs on a desktop computer, connects to the layout over TCP, and stands in for the physical controls with typed commands. It exists so every feature can be built and tested before, and without, the hardware.
- *Pico*: the physical throttle, a Raspberry Pi Pico 2 W with encoders, buttons, keypad and display.

A feature is done when it works in the core and is reachable from the CLI. The Pico product then only has to map real controls onto the same core inputs.

== MVP and later versions

The MVP is everything in the Behavior section that is not marked post-MVP. These are planned for later versions of the core:

- Layout control: turnouts, routes, signals and automation.
- The WiThrottle protocol, for command stations and servers that do not speak DCC-EX native, through a protocol library alongside `libdccex`.
- The JMRI roster as a source of loco names and function labels, through JMRI's JSON interface.
- The items marked post-MVP in the Behavior section.

The DCC-EX protocol itself stays in `libdccex`, a separate repository; the core only uses it.

= Repository layout

```
core/             throttle behavior, hardware-independent
  include/ src/ tests/
products/
  cli/            desktop product: POSIX sockets, terminal input and output
  pico/           physical throttle firmware (pico-sdk), later
tools/            dccex.py, fake command station, capture and replay scripts
hardware/         KiCad schematic and PCB, later
cad/              FreeCAD enclosure, later
docs/             this specification
```

`libdccex` is pulled in by CMake `FetchContent`, pinned to a tag.

Licensing: software (`core/`, `products/`, `tools/`) is MIT, in `LICENSE`. Hardware design files (`hardware/`, `cad/`) are CERN-OHL-P-2.0, the permissive CERN Open Hardware Licence and the hardware counterpart of MIT, in `LICENSE-HARDWARE`.

= Architecture

== Layers

#table(
  columns: (auto, 1fr, auto),
  stroke: 0.5pt + luma(200),
  inset: 6pt,
  [Layer], [Responsibility], [Where],
  [libdccex], [Framing, decoding and encoding DCC-EX messages.], [Separate repo],
  [Core], [What the throttle does: which loco each cab controls, speed and direction, functions, emergency stop, programming, keypad entry, what the display shows. Turns control inputs and decoded events into commands and display state.], [`core/`],
  [UI], [How the display looks: draws the view into a 128 × 64 one-bit framebuffer, in the SSD1309's own memory layout. Shared, so the CLI shows exactly what the OLED will. Freestanding and heap-free, like the core.], [`ui/`],
  [Product], [Everything platform-specific: the event loop, the network connection, reading controls, putting the framebuffer on a display or terminal, storing settings, the clock.], [`products/*/`],
)

== The core's boundary

The core is a state machine with three inputs and three outputs. Products connect these to real hardware or to the terminal.

#table(
  columns: (auto, auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 6pt,
  [Direction], [What], [Form],
  [In], [Control events], [`handle(const Input&)`: an encoder moved, a button was pressed or released, a key was typed.],
  [In], [Bytes from the command station], [`receive(data, len)`: fed to a `libdccex` framer inside the core.],
  [In], [Time], [`tick(now_ms)`: drives timeouts, encoder acceleration, reconnect pacing.],
  [Out], [Bytes to the command station], [A send callback the product supplies.],
  [Out], [Display state], [`view()`: a plain struct describing what should be on screen, plus a change counter so products redraw only when needed.],
  [Out], [Settings to persist], [A save callback with a small fixed-size settings struct; the product decides where it goes.],
)

The core never blocks, never reads a clock on its own, and never touches a socket, file or pin. Given the same inputs it always produces the same outputs, which is what makes it testable without hardware or a layout.

```
             ┌──────────────── product ────────────────┐
 controls ──▶│ Input ─┐                                 │
 network  ──▶│ bytes ─┼─▶ Core ──▶ command bytes ──────▶│──▶ network
 clock    ──▶│ tick  ─┘     │                          │
             │              ├──▶ View ──▶ ui ─▶ pixels ▶│──▶ display / terminal
             │              └──▶ Settings ──▶ save ───▶│──▶ flash / file
             └──────────────────────────────────────────┘
```

== Design constraints for the core

The core follows the same rules as `libdccex`, for the same reasons: it must run unchanged on a microcontroller and on a desktop.

#table(
  columns: (auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 6pt,
  [Constraint], [Rule],
  [Language], [C++17, freestanding headers only, plus `libdccex`.],
  [Memory], [No heap. Fixed capacities, known at compile time.],
  [Errors], [No exceptions, no RTTI.],
  [Concurrency], [Single-threaded. The product calls the core from one thread or core only.],
  [I/O], [None. All I/O goes through the product.],
  [Callbacks], [Function pointer plus context pointer, as in `libdccex`.],
  [Enforcement], [The same CI checks as `libdccex`: include allow-list and no allocation or exception symbols.],
)

Products are not bound by these rules. The CLI uses the full standard library and POSIX; the Pico product uses pico-sdk.

= Controls

The core sees the physical controls as abstract input events. A product turns whatever it has, real encoders or typed commands, into these events. The two cabs are called A and B.

#table(
  columns: (auto, auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 6pt,
  [Control], [Per], [Events],
  [Speed encoder], [cab], [`Turn(cab, detents)` with a signed detent count; `Push(cab)` and `Release(cab)` for its button.],
  [Direction toggle], [cab], [`Direction(cab, Forward | Neutral | Reverse)`, sent on change and once at start-up with the switch position.],
  [Horn button], [cab], [`Press` and `Release`.],
  [Bell button], [cab], [`Press` and `Release`.],
  [Function buttons F-A and F-B], [cab], [`Press` and `Release`.],
  [Emergency stop], [throttle], [`Press` and `Release`.],
  [Keypad], [throttle], [`Key(k)` for `0` to `9`, `*`, `#`, `A` to `D`.],
)

Every button reports press and release, even where the behavior only uses one, so momentary functions and long-press gestures need no new events later. The on/off switch cuts power and is not an input.

= Behavior

This section is the feature list. Each item becomes core tests, then CLI commands.

== Cabs and trains

- Each cab drives at most one *train*: one loco, or several running as a consist (see Consists). A cab with no train ignores speed, direction and function controls.
- Assigning a loco to a cab makes it a one-loco train and sends `<t cab>`, so the cab starts from the station's current speed, direction and functions rather than assuming zero.
- Loco broadcasts update every cab holding that address, whichever client caused the change. The command station, not the throttle, is the source of truth.
- The same loco may be on both cabs. Both then show the same state.
- Reassigning or clearing a cab leaves its previous train exactly as it was, running or not. This is how one throttle runs more trains than it has cabs: set a train going, swap in another, and come back to the first by assigning it again. Because assignment starts from the station's state, the cab picks up the train at its current speed and direction.

== Consists

The throttle maintains consists itself, in the MVP: it sends every command for the train to each loco in it. Nothing is programmed into the decoders, so a consist can be built and broken up at any time without touching CVs.

- A train has up to `kMaxUnits` locos, a compile-time constant, 10 to start. The first is the *lead*.
- Each loco has a *facing*: the same way as the train, or reversed, for units coupled back to back.
- Speed and direction go to every unit. A reversed unit is sent the opposite direction, so the whole train moves the same way. The rate limit applies to the train as a whole.
- The direction lever, the cab's emergency stop and the layout emergency stop act on the whole train.
- Function buttons and keypad function toggles go to the lead or to every unit, set per function (see Functions).
- The cab shows the lead's state.
- *Drift:* the throttle keeps each unit's state from broadcasts. If a unit stops matching what the train was last commanded, because another throttle drove it or the station stopped it, the cab shows a warning rather than leaving a silently split train.
- Units are added only while the train is stopped, so a loco never lurches into a moving train. The new unit is sent the train's stopped state at once, which sets its direction.
- Removing a unit leaves that loco as it was, like clearing a cab. Removing the lead makes the next unit the lead. Removing the last unit clears the cab.
- A consist exists only on this throttle. If the throttle restarts, the units keep their last commands but are no longer grouped. Saving named consists in settings is post-MVP.
- Consists rely on speed-matched decoders, as any consist does.

#open[Post-MVP: advanced consists, programming CV19 so the decoders answer a shared consist address. They work from any throttle and survive restarts, at the cost of programming CVs and decoder support. A train could then be either a set of units or one consist address.]

== Recent trains

- The throttle keeps a list of every train driven from a cab since it was switched on, most recently used first: single locos and consists, with each consist's units and facings. Switching between trains is then a matter of picking from the list rather than retyping addresses or rebuilding consists.
- Each entry shows the train's latest state from broadcasts, including speed and direction, so the list also shows which trains are still running while they are not on a cab.
- The list has a fixed capacity, 16 trains. When it is full, the least recently used train that is not on a cab drops off.
- The list is not saved; it starts empty at every power-on.
- A train is its units and their facings, in order. Loco 3 alone and the consist 3 + 4015 reversed are different trains, so both can be recalled.
- A train moves to the front of the list when it is put on a cab, by address or from the list. Putting on a train the list already has reuses its entry instead of adding another.
- While a train is on a cab, its entry follows the cab: adding and removing units changes the entry. If that makes it the same as another entry not on a cab, the other entry is dropped.
- Clearing or reassigning a cab leaves its train in the list.
- Each entry's speed, direction and emergency stop come from its lead's broadcasts.
- Browsing (`A` `A`): the prompt shows the train, e.g. "Cab A recent: 3+4015r". Further presses of the same cab's key step to the next train, wrapping at the end. With nothing to show, "Cab A recent: none", and `#` does nothing. A digit starts address entry with that digit; `*` abandons.
- Putting a train on a cab from the list asks the station for every unit's state, as assigning a loco does, and the encoder waits for the lead's.

== Speed

- Encoder detents change the commanded speed, one step per detent, clamped to 0 to 126.
- Post-MVP, acceleration: slow turning moves one step per detent, fast turning moves more. The rate comes from detent timing, which is why the core takes the time through `tick()` from the start.
- The encoder button is an emergency stop for that cab's loco; see Emergency stop.
- Speed commands are sent at most every 50 ms per cab while the encoder moves, always ending with the final value, so a fast spin does not flood the link. The display follows the encoder at once.
- Stops and reversals from the direction toggle are sent immediately, never held back by that limit.
- The encoder does nothing until the station has reported the loco's state after assignment, so a cab never drives a running loco from a guessed speed.
- While a speed change waits for the limit, a broadcast echoing the older speed does not undo it. An emergency stop reported by the station always wins and cancels the waiting change.

#open[Post-MVP: the acceleration curve, its thresholds and multipliers. To be tuned in the CLI first, then on real encoders.]

== Direction

#decision[Neutral holds speed at 0 and the encoder is ignored, like a locomotive reverser. Moving the toggle while the loco is moving first sets speed 0, then changes direction. A toggle that disagrees with the loco's direction on assignment takes effect only when the loco is stopped.]

== Functions

- The MVP supports the standard function range, F0 to F28: the functions DCC sends in its regular function packets, which the command station keeps refreshing. F29 and above use a different DCC mechanism and come later.
- Each button triggers one function, either momentary (on while held) or latching (toggles on press). Defaults: horn F2 momentary, bell F1 latching, F-A F0 (headlight) latching, F-B F3 latching.
- Any function from F0 to F28 can be toggled from the keypad, for functions without a button.
- Each function is routed either to the lead only or to every unit of a consist, set per function. The default is lead only, so horn, bell and lights come from the front of the train; something like a sound-mute function can be set to go to every unit. The routing is stored in settings.
- Function state comes from broadcasts, so a latching button always toggles from the true current state. For a consist, the state shown is the lead's.
- Like the encoder, buttons and keypad toggles do nothing until the station has reported the train's state after assignment.
- The display shows a function's new state as soon as it is sent; the station's broadcast then confirms it.
- A latching function routed to every unit sets every unit to the lead's new state, which also brings stray units back into line.
- Releasing a momentary button turns the function off on exactly the locos its press turned on, even if the cab was reassigned or the consist changed while it was held, so a horn is never left sounding.
- From the keypad, `C`, then the cab, then the function number and `#`. Prompts: "Function on cab:", then "Cab A function: 5". Refusals use the same line: "0 to 28", "no train", "no state yet".

=== Settings

The button assignments and the per-function routing are the core's settings: for each of horn, bell, F-A and F-B, a function number and whether it is momentary or latching; and for each function, lead or train. They start at the defaults above. A product can read and replace them, and is responsible for saving them; the CLI keeps them in a file of typed commands (see Typed commands), and the Pico product will store them in flash.

In the MVP the button assignments are one set for the whole throttle. Post-MVP, per-loco maps come with the JMRI roster, which already holds each loco's function labels.

== Emergency stop

- The emergency stop button stops the whole layout: it sends `<!>`, setting every loco to emergency stop, then `<0>`, turning off track power.
- Sending `<!>` first matters: when power comes back on, every loco is still commanded to stop, so nothing moves until someone turns it up.
- Power stays off until it is turned on again from the keypad. Both cabs show the stop at once, without waiting for the station; each resumes when its encoder is next turned up from 0.
- Each cab can also stop just its own loco: pressing that cab's encoder button sends an emergency stop for that loco alone, `<t cab -1 dir>`, on press, with no hold time. Power and every other train are left alone.
- A loco stopped this way resumes when its encoder is next turned up from 0. Bringing a train to a normal stop is done by turning the encoder down.
- For a consist, the cab's stop goes to every unit.
- Both stops work before the station has reported a train's state: stopping never waits. The cab shows the stop at once, and a speed change waiting for the rate limit is dropped.

== Track power

- `D 1` sends `<1>` and `D 0` sends `<0>`: all tracks on or off.
- The view shows track power as reported by the station, never assumed from what was sent: *on* when every track is on, *off* when every track is off, *partial* when they differ, and *unknown* until the station has said, including after a reconnect until `<s>` is answered.
- The station reports power for all tracks at once (`<p1>`), per track (`<p0 B>`), or per role (`<p1 MAIN>`). A report for all tracks sets every track; a per-track report changes that one; a main or join role turned on counts as on. Programming-track reports are ignored, since the programming track being off is normal.


== Keypad

The keypad drives every action that is not a dedicated control. The four letter keys start entries: `A` and `B` for the cabs, `C` for functions, `D` for the menu.

=== Entries

#table(
  columns: (auto, auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 5pt,
  [Action], [Keys], [Notes],
  [Assign a loco to a cab], [`A` address `#`], [`B` for cab B. Example: `A 4014 #`.],
  [Assign a recent train], [`A` `A` ... `#`], [Each further press of the cab's key steps through the recent list, most recent first, skipping the train already on that cab. `#` assigns the one shown, consist and all. Typing a digit switches to address entry.],
  [Clear a cab], [`A` `#`], [`#` with nothing entered. The loco keeps running.],
  [Toggle a function], [`C` cab function `#`], [Example: `C A 5 #` toggles F5 on cab A's loco. Functions 0 to 28.],
  [Add a unit to a consist], [`D 5` cab address `#` facing], [Facing is `1` for the same way as the train, `2` for reversed. The train must be stopped. Example: `D 5 A 4015 # 2`.],
  [Remove a unit], [`D 6` cab address `#`], [The loco keeps running as it was.],
  [Track power on], [`D 1`], [Takes effect on the second key, no `#`.],
  [Track power off], [`D 0`], [],
  [Program on the main], [`D 2` cab CV `#` value `#` `#`], [Writes a CV on the cab's loco, or a consist's lead, while it is on the layout. The final `#` confirms, from the prompt "Write CV 29 = 6 to 3? #"; see Programming.],
  [Read a CV], [`D 3 1` CV `#`], [Programming track. After `D 3` the prompt lists the four: "Prog: 1 read 2 write 3 addr 4 set".],
  [Write a CV], [`D 3 2` CV `#` value `#`], [Programming track.],
  [Read the address], [`D 3 3`], [Programming track.],
  [Write the address], [`D 3 4` address `#`], [Programming track. Short or long is chosen by the command station from the value.],
)

=== Rules

- *Confirmation:* only programming on the main asks for it. After the value, the display shows what will be written and to which loco, for example "Write CV 3 = 10 to 4014?"; `#` sends it, `*` abandons it. Writing on the main reaches whatever loco has that address, with no read-back, so one deliberate extra key is worth it there. Nothing else confirms.
- *Correcting:* `*` deletes the last digit typed. `*` with nothing typed in the current step abandons the whole entry.
- *Starting over:* a letter key that the current step does not expect abandons the entry and starts a new one with that key. In steps that ask for a cab, `A` and `B` choose the cab instead.
- *Out of range:* a number outside its range (address 1 to 10239, function 0 to 28, CV 1 to 1024, value 0 to 255) is refused when `#` is pressed. The display says why, and the step stays open with its digits cleared.
- *Timeout:* an entry with no key pressed for 10 seconds is abandoned.
- *Never blocking:* encoders, buttons, direction toggles and the emergency stops keep working while an entry is in progress.
- *Prompt:* the entry in progress and what the next key should be are part of the view, for example "Cab A address: 40\_" or "CV number:", so the display always shows what is expected.

#open[Review this grammar in the CLI before building it on hardware: key choices, the recent-list gesture, and the 10-second timeout.]

=== Future: on-screen menus with a navigation stick

Worth exploring: a five-way navigation switch (up, down, left, right, press) alongside the keypad, not replacing it. The keypad stays the fast path for anything with a number in it; the menus make the rest discoverable, chosen by moving a highlight instead of from key sequences that have to be remembered. The recent trains list, consist building, function toggles and programming would all become lists to scroll through.

Two things keep this option open at little cost:

- *Core input:* the core would gain one more event, `Navigate(Up | Down | Left | Right | Select)`. Menus would be part of the core's state and the view, like the keypad prompt is now, so the CLI could try menus before any hardware exists.
- *Hardware:* the TCA8418 keypad scanner handles far more keys than the 3 by 4 keypad uses, so a navigation switch can sit on its matrix without using more Pico pins.

== Programming

- *On the main*, for a cab's loco: enter CV number and value, confirm, and the core sends `<w cab cv value>` to the lead. There is no reply to show, only that it was sent: "Sent CV 29 = 6 to 3".
- *On the programming track*: read a CV (`<R cv>`), write a CV (`<W cv value>`), read the address (`<R>`), write the address (`<W address>`). No confirmation.
- Ranges: CV 1 to 1024, value 0 to 255, address 1 to 10239. A value out of range is refused in the prompt, like an address.
- One programming-track operation at a time, as the command station requires. While one is under way the view shows what it is doing ("Reading CV 29..."), and `D 3` is refused with "Programming track busy". Driving goes on as normal meanwhile.
- The operation ends with its reply: `<v cv value>` for a read, `<r cv value>` for a write, `<r address>` and `<w address>` for the address. A reply for another CV or another operation is ignored, since the station may be answering another throttle. A value of -1 means the decoder did not answer: "CV 29: no answer from loco".
- It also ends on `<X>` ("refused by station"), after 15 seconds with no reply ("no reply"; reads verify bit by bit and can take several seconds), or if the connection drops ("connection lost").
- The result stays in the view until the next keypad key, which still does its usual job.
- While disconnected, nothing is sent and the result is "Not connected".

== Connection

- The product opens the connection; the core is told when it is up or down.
- On connect the core sends `<s>` for version and power state, and `<t cab>` for each assigned loco, to resynchronize.
- While disconnected, controls still update the display but nothing is sent; on reconnect the station's state wins.

= View model

The view is the complete description of what the display shows. The `ui` layer turns it into pixels; the CLI and the Pico product only put those pixels somewhere. Neither decides what to show or how it looks.

- Per cab: the train's units with their facings, or none; speed, direction, emergency stop and function states, from the lead; a drift warning.
- Throttle: connection state, track power (on, off, partial or unknown), the command station's version and description from `<s>` (forgotten on disconnect), the keypad prompt in progress, and the programming line: what a programming operation is doing, or its last result, with a busy flag. The programming track is shared, so this is not per cab.
- The recent trains list, most recent first: each train's units and facings, its latest speed, direction and emergency stop, and which cab it is on, if any.
- A change counter that increments whenever anything in the view changes.

= Display

A 2.42 inch SSD1309 OLED: 128 × 64 pixels, one bit each. Text is a 5 × 7 font in 6 × 8 cells, so a line holds 21 characters and the screen 8 lines. This is a first pass, to be tried in the CLI's display mode before the hardware exists.

```
 ┌────────────────────────────────────────────┐
 │ PWR ON          PROG              ONLINE    │  status bar
 ├──────────────────────┬─────────────────────┤
 │ 3+4015r              │ 4014                │  the train
 │  ▄▄  ▄▄▄             │   ▄▄                │
 │   █    █  ▶          │  █  █  ◀            │  speed, 3× size,
 │   █  ▄▄█             │  █  █               │  and direction
 │  ▄█▄ ▄▄█             │   ▀▀                │
 │ F0 1 3               │ ▌STOP▐              │  functions, or state
 ├──────────────────────┴─────────────────────┤
 │ Cab A address: 40                           │  prompt, or programming
 │                                             │  (two lines, wrapped)
 └────────────────────────────────────────────┘
```

- *Status bar:* track power ("PWR ON", "PWR OFF", "PWR PART", "PWR ?"), "PROG" while a programming-track operation is under way, and the connection, "ONLINE" or "OFFLINE". Plain text: reversed letters on the screen's top edge lose their tops, and there is no row to spare for a margin.
- *Cabs:* cab A on the left and cab B on the right, matching the two encoders. Each shows:
  - The train: its units joined by `+`, reversed units marked `r`. If that does not fit in 10 characters, the lead and a count: "4015 +3".
  - Speed in digits three times the text size, and the direction as an arrow; "N" when the lever is in neutral; "?" until the station has reported the train's state.
  - One line of state, most important first: "STOP" in reverse for an emergency stop, then "DRIFT", then "waiting" until the state is known, then the functions that are on ("F0 1 3"), cut short with ">" if they do not fit.
  - An empty cab shows its name and "no train".
- *Bottom two lines:* the keypad prompt while an entry is open, otherwise the programming line, wrapped at spaces.
- The framebuffer is laid out as the SSD1309 expects (eight vertical pixels per byte, 128 bytes per page, 8 pages), so the Pico sends it unchanged.

= CLI product

== Shape

- Runs on macOS and Linux as `dnt-cli --host <host> --port <port> [--settings <file>]`. Connects to JMRI's DCC++ over TCP server, or straight to a command station with WiFi, and reconnects every 2 seconds if the connection drops. Once connected it prints the station's description, e.g. "station: DCC-EX V-5.6.6 / MEGA / ...".
- One thread, one `poll()` loop over standard input and the socket, calling the core exactly as the firmware's main loop will.
- Two ways in. *Live keys* is the main interactive mode: single keystrokes act as the throttle's controls, with no Enter. *Typed commands* cover everything else and are what scripts use; in live mode, `:` opens a one-line prompt for them.
- *Display mode* (`--display`): full screen, the OLED drawn pixel for pixel from the `ui` framebuffer with half-block characters (two pixels per character cell, so pixels come out square), and beneath it the controls as the physical throttle has them: each cab's lever, the buttons held, and the key legend. Live keys and `:` commands work as usual. It needs a terminal of at least 132 × 40; the CLI says so if the terminal is smaller.
- `screen` prints the current display as text, for scripts and tests.

== Live keys

A cab is selected, and the control keys act on it. Lowercase letters are controls; digits, `*`, `#` and capital `A` to `D` are keypad keys, so the two never collide. A button is released on the cab it was pressed on, even if Tab changed the selection while it was held, so a horn is never left sounding on the other cab.

#table(
  columns: (auto, auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 5pt,
  [Key], [Control], [Effect],
  [Tab], [none], [Switch the selected cab between A and B. The status line shows which is selected.],
  [Up, Down], [Speed encoder], [One detent per keystroke. Holding the key auto-repeats, like spinning the knob.],
  [`f`, `n`, `r`], [Direction toggle], [Forward, neutral, reverse.],
  [`x`], [Encoder button], [Emergency stop for the selected cab's loco.],
  [`h`], [Horn], [Sounds while the key is held.],
  [`b`], [Bell], [Press on, press off.],
  [`j`, `k`], [F-A, F-B], [Press on, press off.],
  [`!`], [Emergency stop], [Stops every loco and turns track power off.],
  [`0`-`9`, `*`, `#`, `A`-`D`], [Keypad], [Typed as-is: `A4014#` assigns loco 4014 to cab A.],
  [`:`], [none], [Opens the typed-command prompt; Enter runs the command, Escape abandons it.],
  [Ctrl-C], [none], [Quit.],
)

The key choices are a first pass and easy to change.

*Holding keys.* Ordinary terminals send characters when a key goes down and repeats while it is held, but nothing when it is released. Momentary controls such as the horn need the release, so the CLI uses the kitty keyboard protocol where the terminal supports it, which reports press, repeat and release separately. Elsewhere it falls back to treating a key as released once its auto-repeat stops, which makes a momentary control last at least the key-repeat delay and end that much late. Either way the core receives ordinary press and release events.

The CLI keeps track of which keys are down. A press for a key already down is a repeat, and a release for a key it never saw pressed is ignored. Both cases occur in practice:

- iTerm2, tested 28 November 2026 with its default settings, reports presses and releases, but sends auto-repeat as further presses instead of the protocol's repeat events.
- A key held when the CLI starts, typically the Enter that launched it, produces a release with no press.

== Typed commands

Throttle commands produce exactly the core input events the physical controls produce, so anything done in the CLI is something the throttle can do, and nothing more. Cabs are `a` and `b`.

#table(
  columns: (auto, auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 5pt,
  [Command], [Control], [Effect (see Behavior)],
  [`turn a +3`, `turn b -1`], [Speed encoder], [Speed up or down one step per detent.],
  [`dir a fwd`, `dir a n`, `dir a rev`], [Direction toggle], [Forward, neutral, reverse.],
  [`press enc a`], [Encoder button], [Emergency stop for cab A's loco only.],
  [`press horn a`, `release horn a`], [Horn], [F2 by default, sounding while held.],
  [`press bell a`], [Bell], [Toggles F1 by default.],
  [`press fa a`, `press fb a`], [Function buttons], [Toggle F0 and F3 by default.],
  [`press estop`], [Emergency stop], [Stops every loco and turns track power off.],
  [`key A 4014 #`], [Keypad], [Keys in order; spaces are ignored, so `key A4014#` is the same. Follows the keypad grammar.],
)

Every button takes `press`, `release`, or `tap`, which is a press followed by a release. Every press should be followed by a release, as on the real controls; the core relies on releases for momentary functions such as the horn.

Settings (see Functions):

#table(
  columns: (auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 5pt,
  [Command], [Effect],
  [`route 5 train`, `route 5 lead`], [Send function 5 to every unit of a consist, or only to the lead.],
  [`button horn 2 momentary`], [Assign a button (`horn`, `bell`, `fa`, `fb`) to a function, momentary or latching.],
  [`settings`], [Print the current settings.],
)

The CLI keeps settings in a file of these same commands, `$XDG_CONFIG_HOME/dnt-cli/settings` or else `~/.config/dnt-cli/settings`, or the file named by `--settings`. It reads the file at start-up and rewrites it whole after every change, through a temporary file so it is never left half written. The file can be edited by hand. A file with a bad line is reported with its line number and left alone: the CLI uses the defaults and saves nothing that session.

Development helpers, not throttle features:

#table(
  columns: (auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 5pt,
  [Command], [Effect],
  [`connect host port`, `disconnect`], [Open or close the connection to the command station or JMRI, to exercise connection loss and resynchronization.],
  [`view`], [Print the full view.],
  [`recent`], [Print the recent trains list.],
  [`raw <...>`], [Send a native command directly, bypassing the core.],
  [`log on`, `log off`], [Show every message sent and received.],
  [`wait 500`], [Pause for the given milliseconds, for scripts.],
  [`quit`], [Exit.],
)

The view is printed as a status line whenever it changes. Commands can come from a file or a pipe, so scripted sessions double as integration tests.

If the navigation stick is adopted, `nav up`, `nav down`, `nav left`, `nav right` and `nav select` will drive it the same way.

= Pico product

Later. The plan from the hardware discussion stands: Pico 2 W, two encoders on PIO, per-cab buttons and toggles on GPIO, keypad on a TCA8418 and a 2.42 inch SSD1309 OLED on I2C, 2 AA cells into VSYS through an ideal diode. Core 1 runs WiFi and the connection; core 0 runs input, the core and the display, with messages passed between them through a queue.

= Testing

- *Core unit tests* with doctest on the host. A fake transport records commands sent; a fake clock is advanced by the test. Tests read as scenarios: assign loco 3 to cab A, turn the encoder 5 detents, expect `<t 3 5 1>`.
- *Recorded traffic* from the layout, replayed into the core, checking the view.
- *A fake command station*, `tools/fake_station.py`: a small server that answers like DCC-EX and broadcasts to every client like JMRI, so CLI sessions can run in CI and failure cases can be produced on demand.
- *Scripted CLI sessions* against the fake station, checking both the commands the station receives and the CLI's output. Run by `ctest` as `cli.integration`.
- *Manual sessions* against the layout through JMRI.

= Build

- CMake with presets: `host` builds the core, its tests and the CLI; `pico` cross-compiles the firmware with pico-sdk.
- `libdccex` by `FetchContent`, pinned to a tag.
- The core is a library target; each product is an executable that links it.

= Open questions

#table(
  columns: (auto, 1fr),
  stroke: 0.5pt + luma(200),
  inset: 5pt,
  [Topic], [Question],
  [Acceleration], [Post-MVP: curve and thresholds for encoder acceleration.],
  [Navigation stick], [Explore a five-way navigation switch and on-screen menus, alongside the keypad.],
)
