# MircaleIRC

An mIRC-shaped IRC client for Linux — Qt6, C++20, clean-room.

This is a feature clone, not a port. Nothing is decompiled, extracted, or
copied from mIRC; the observable behaviour is reimplemented from the public
protocol specifications and mIRC's published documentation. Icons are drawn
from scratch. The name is deliberately not mIRC's.

## Status

**Phase F1 — connection and session model.** There is no interface yet, but
there is a working client: `mircale-cli` connects over TLS, registers, joins
channels and tracks who is in them.

| Phase | | |
|---|---|---|
| ~~F0~~ | Foundation and line parser | done |
| **F1** | Connection, session model, event bus | **current** |
| F2 | Text widget and window frame | |
| F3 | Daily driver | |
| F4 | DCC and CTCP → v0.1 | |
| F5 | The mSL scripting engine | |
| F6 | Theme, icons, packaging | |

## Building

```sh
cmake -S . -B build -DMIRCALE_WERROR=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

Qt 6 (`qt6-base-dev`) is needed for the transport and the CLI. The protocol
core needs nothing but CMake and a C++20 compiler, and can be built alone
with `-DMIRCALE_BUILD_QT=OFF` — which is also how the sanitizer CI job runs.

## Trying it

```sh
build/apps/mircale-cli/mircale-cli irc.libera.chat -n yournick -c '#somechannel'
```

Type to talk, `/join`, `/part`, `/msg`, `/me`, `/names`, `/quit`. `--raw`
shows the protocol in both directions, and `/raw <line>` puts one on the wire
unmodified. This client stays in the tree after the GUI lands: it is the
fastest way to see what the server actually said.

## Layout

```
libmircale/          protocol core — pure C++, no Qt, no I/O
  include/mircale/   public headers
  src/               implementation
libmircale-net/      the transport — the only code that owns a socket
apps/mircale-cli/    headless client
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

## The event bus

Every event travels on one bus, inbound and outbound alike, and handlers run
in priority order with the right to halt an event before it reaches the ones
behind them.

```
server → transport → Session → [ bus ] → script → interface
                       ↑                    ↓
                       └──────── halt ──────┘
```

This is the single decision the rest of the project leans on. Because
outbound messages are published too, the transport is an ordinary subscriber
rather than a privileged destination — nothing has a private path to the
socket. Placing the scripting engine at `kScriptPriority`, ahead of the
transport, is therefore all it will take in F5 to let a script rewrite or
suppress an outgoing command, which is what mIRC exposes as `/halt`.

Wiring components straight to each other would be simpler today and would
require rebuilding all of them later. `test_eventbus.cpp` and the last few
cases in `test_session.cpp` pin the behaviour now so it cannot drift.

## Design notes

Worth knowing before you touch the parser:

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

