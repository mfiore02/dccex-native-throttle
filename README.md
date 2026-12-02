# dccex-native-throttle

A WiFi handheld throttle for [DCC-EX](https://dcc-ex.com) layouts, speaking the DCC-EX native
protocol through [libdccex](https://github.com/mfiore02/libdccex). It has physical controls for two
trains at once, and can run more by swapping locos in and out of its two cabs.

The throttle's behavior lives in a hardware-independent **core**; how its 128 × 64 OLED looks lives
in a **ui** library that draws the core's view into a framebuffer. Both are freestanding and
heap-free. Several **products** are built from them:

- **CLI:** runs on a desktop, connects to the layout over TCP, and stands in for the physical
  controls with typed commands, so every feature can be built and tested without hardware.
- **Pico:** the physical throttle, on a Raspberry Pi Pico 2 W.

This is not an official DCC-EX project.

## Status

The MVP's behavior is complete in the core and the CLI: speed and direction, consists, functions,
emergency stops, track power, recent trains, programming on the main and the programming track,
and saved settings. The CLI's display mode shows the OLED screen exactly as the Pico will draw it.
The Pico product is next. The design is in [`docs/spec.typ`](docs/spec.typ); build the PDF
with [Typst](https://typst.app): `typst compile docs/spec.typ`.

## Building and testing

Requires CMake 3.21+ and a C++17 compiler: GCC or Clang on Linux, or Apple clang (Xcode
Command Line Tools) on macOS. libdccex and doctest are fetched automatically.

The `native` preset builds the core, the desktop CLI and all tests for the machine you're on:

```sh
cmake --preset native
cmake --build --preset native
ctest --preset native
```

`native-asan` is the same with AddressSanitizer and UndefinedBehaviorSanitizer, in
`build/native-asan`. Without presets, the plain form still works:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

Options:

| Option | Default | |
|---|---|---|
| `DNT_BUILD_CLI` | on for Linux and macOS host builds, off when cross-compiling | the desktop CLI |
| `DNT_BUILD_TESTS` | on when this is the top-level project | tests and design-rule checks |
| `DNT_WERROR` | on when this is the top-level project | warnings are errors |
| `DNT_MAX_UNITS` | 10 | most locos in one consist (1 to 255) |

To build against a local libdccex checkout instead of the pinned commit, add
`-DFETCHCONTENT_SOURCE_DIR_LIBDCCEX=../libdccex` to the configure command. For personal presets
(say, one that does that), put them in `CMakeUserPresets.json`, which git ignores.

## Running the CLI

```sh
./build/native/products/cli/dnt-cli --host <jmri-or-command-station> --port <port>
```

With JMRI, enable the DCC++ over TCP server (DCC-EX menu) and use its port. The CLI reconnects on
its own if the connection drops.

In a terminal, single keys are the controls, acting on the selected cab:

| Key | Does |
|---|---|
| Up / Down | Speed, one step per press; hold to keep turning |
| Tab | Switch between cab A and B |
| `f` `n` `r` | Direction lever: forward, neutral, reverse |
| `h` | Horn (F2), while held |
| `b`, `j`, `k` | Bell (F1), F-A (F0, headlight), F-B (F3): each press toggles |
| `x` | Emergency stop for the selected cab's loco |
| `!` | Emergency stop for the whole layout |
| `0`-`9` `*` `#` `A`-`D` | Keypad, e.g. `A4014#` puts loco 4014 on cab A |
| `:` | Type a command (`:help` lists them) |
| Ctrl-C | Quit |

Keypad entries worth knowing (the spec has the full grammar):

| Keys | Does |
|---|---|
| `A` address `#` | Put a loco on cab A (`B` for cab B); `A#` clears the cab |
| `AA` … `#` | Recent trains: each `A` steps to the next, `#` puts it on cab A, consists included |
| `D1`, `D0` | Track power on, off |
| `C` cab function `#` | Toggle a function, e.g. `CA5#` toggles F5 on cab A |
| `D5` cab address `#` facing | Add a unit to a consist: facing `1` same way, `2` reversed |
| `D6` cab address `#` | Remove a unit from a consist |
| `D2` cab CV `#` value `#` `#` | Program on the main: writes a CV on the cab's loco (a consist's lead); the last `#` confirms |
| `D3` then `1` CV `#` | Programming track: read a CV |
| `D3` then `2` CV `#` value `#` | Programming track: write a CV |
| `D3` then `3` / `4` address `#` | Programming track: read / write the address |

Functions go to a consist's lead unless routed to the whole train. `:route 8 train` sends F8 to
every unit; `:button horn 2 momentary` reassigns a button; `:settings` shows the current settings, and `:recent` lists the recent trains.
Settings are saved in `~/.config/dnt-cli/settings` (or `$XDG_CONFIG_HOME/dnt-cli/settings`) as the same
`route` and `button` commands, so the file can be edited by hand; `--settings <file>` uses another file.

### Display mode

`--display` runs the CLI full screen as the physical throttle: the OLED drawn pixel for pixel by the
same ui code the Pico uses, and beneath it each cab's lever and held buttons, the key legend, the
`:` command line and recent messages. It needs a terminal of at least 132 × 40.

```sh
./build/native/products/cli/dnt-cli --host localhost --port 2560 --display
```

In scripts, `screen` prints the display as half-block characters. To look at the layout as images,
`build/native/ui/dnt_ui_snapshots <dir>` renders the test scenarios as PBM files and
`tools/oled_png.py <dir>/*.pbm <dir>` turns them into PNGs that look like the panel.

### Programming

Programming results show on the status line ("Reading CV 29...", then "CV 29 = 6") until the next
keypad key. The programming track does one operation at a time.

Terminals that support the kitty keyboard protocol, including iTerm2, Ghostty, kitty and WezTerm,
report key releases, so the horn sounds exactly as long as `h` is held. Elsewhere the CLI infers
releases from auto-repeat.

Without a terminal, the CLI reads typed commands from standard input, one per line, which makes
sessions scriptable:

```sh
printf 'wait 300\nkey A3#\nwait 200\nturn a +5\nwait 200\nquit\n' | ./build/native/products/cli/dnt-cli --host localhost --port 2560
```

After assigning a loco, give the station a moment to report its state: until it does, the encoder
is ignored, so a cab never drives a train from a guessed speed.

`tools/fake_station.py` is a stand-in command station for trying the CLI without a layout:
`python3 tools/fake_station.py --port 2560`.

`tools/dccex.py` is a MicroPython test client used to prove the network path to JMRI.

## License

- Software (`core/`, `products/`, `tools/`): MIT. See [LICENSE](LICENSE).
- Hardware design files (`hardware/`, `cad/`): CERN-OHL-P-2.0, the permissive CERN Open Hardware
  Licence. See [LICENSE-HARDWARE](LICENSE-HARDWARE).
