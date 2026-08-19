# MircaleIRC

An mIRC-shaped IRC client for Linux — Qt6, C++20, clean-room.

This is a feature clone, not a port. Nothing is decompiled, extracted, or
copied from mIRC; the observable behaviour is reimplemented from the public
protocol specifications and mIRC's published documentation. Icons are drawn
from scratch. The name is deliberately not mIRC's.

## Status

**Phase F0 — protocol core.** The client does not exist yet. What exists is
`libmircale`, the wire-format layer everything else will be built on.

| Phase | | |
|---|---|---|
| **F0** | Foundation and line parser | **current** |
| F1 | Connection, session model, event bus | |
| F2 | Text widget and window frame | |
| F3 | Daily driver | |
| F4 | DCC and CTCP → v0.1 | |
| F5 | The mSL scripting engine | |
| F6 | Theme, icons, packaging | |

## Building

Nothing but CMake and a C++20 compiler is needed at this phase — no Qt, no
network, no vendored dependencies.

```sh
cmake -S . -B build -DMIRCALE_WERROR=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

## Layout

```
libmircale/          protocol core — pure C++, no Qt, no I/O
  include/mircale/   public headers
  src/               implementation
tests/               unit tests and the small harness they run on
```

### The one rule about libmircale

**It never gains a dependency on Qt or on any I/O facility.** Data in, data
out. This is what makes the entire IRC wire format testable without opening a
socket or creating a widget, and it is the reason the test suite runs in
milliseconds. Everything that needs a socket belongs in the layer above.

## What libmircale does today

`parse()` turns a protocol line into a `Message`; `serialize()` turns it back.
Between them they cover RFC 1459/2812 as extended by IRCv3 message tags:

```cpp
#include "mircale/parser.h"

const auto result = mircale::parse(
    "@time=2026-08-19T18:00:00.000Z :jonaz!~j@host PRIVMSG #linux :hello");

if (result.ok()) {
    const mircale::Message& msg = result.message;
    msg.command;                  // "PRIVMSG"
    msg.prefix.nick;              // "jonaz"
    msg.param(0);                 // "#linux"
    msg.param(1);                 // "hello"
    msg.tags.value("time");       // "2026-08-19T18:00:00.000Z"
}
```

Malformed input is reported through `ParseResult::error`, never thrown and
never silently dropped — a client that hides protocol errors is a client
nobody can debug.

Deliberate design notes worth knowing before you touch the parser:

- **Runs of spaces between fields are tolerated.** The RFC allows exactly one.
  Real networks and real clients emit more, and rejecting those lines loses
  messages for no gain.
- **`Message::trailing` records whether the last parameter was written with a
  colon.** The RFC attaches no meaning to it, but the colon is conventional on
  message text and absent on channel names, so a client that relays what it
  received should reproduce what it saw.
- **`serialize()` round-trips anything `parse()` produced**, byte for byte,
  with two documented normalisations: `@foo=` collapses to `@foo`, and runs of
  spaces collapse to one.

## Testing

The harness in `tests/testing.h` is about 90 lines, written rather than
imported so that the suite builds offline with nothing but a compiler. The
`TEST`/`CHECK` macros map onto Catch2 or GoogleTest with a header swap if the
suite ever outgrows it.

CI additionally runs the suite under AddressSanitizer and
UndefinedBehaviorSanitizer. The parser walks buffers by index and hands out
`string_view`s into them, which is exactly the shape of code where a rare
crash on live traffic starts as an untested off-by-one.

## Licence

GPL-3.0-or-later. See `LICENSE`.

