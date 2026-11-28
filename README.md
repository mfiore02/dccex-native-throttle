# dccex-native-throttle

A WiFi handheld throttle for [DCC-EX](https://dcc-ex.com) layouts, speaking the DCC-EX native
protocol through [libdccex](https://github.com/mfiore02/libdccex). It has physical controls for two
trains at once, and can run more by swapping locos in and out of its two cabs.

The throttle's behavior lives in a hardware-independent **core**. Several **products** are built
from it:

- **CLI:** runs on a desktop, connects to the layout over TCP, and stands in for the physical
  controls with typed commands, so every feature can be built and tested without hardware.
- **Pico:** the physical throttle, on a Raspberry Pi Pico 2 W.

This is not an official DCC-EX project.

## Status

Early development. The core handles loco assignment from the keypad, speed and direction, and
connection and resynchronization. The design is in [`docs/spec.typ`](docs/spec.typ); build the PDF
with [Typst](https://typst.app): `typst compile docs/spec.typ`.

## Building and testing

Requires CMake 3.21+ and a C++17 compiler. libdccex and doctest are fetched automatically.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

To build against a local libdccex checkout instead of the pinned commit, add
`-DFETCHCONTENT_SOURCE_DIR_LIBDCCEX=../libdccex` to the first command.

`tools/dccex.py` is a MicroPython test client used to prove the network path to JMRI.

## License

- Software (`core/`, `products/`, `tools/`): MIT. See [LICENSE](LICENSE).
- Hardware design files (`hardware/`, `cad/`): CERN-OHL-P-2.0, the permissive CERN Open Hardware
  Licence. See [LICENSE-HARDWARE](LICENSE-HARDWARE).
