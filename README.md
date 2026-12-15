# MiracleIRC

An mIRC-shaped IRC client for Linux — Qt6, C++20, clean-room.

This is a feature clone, not a port. Nothing is decompiled, extracted, or
copied from mIRC; the observable behaviour is reimplemented from the public
protocol specifications and mIRC's published documentation. Icons are drawn
from scratch. The name is deliberately not mIRC's.

## Status

**Phase F2 — the interface.** There is a real client now: MDI windows, a
scrollback view that renders the full mIRC colour palette, a nick list, a
window tree, and an edit box with history, tab completion and the Ctrl+B/K/U
formatting shortcuts.

| Phase | | |
|---|---|---|
| ~~F0~~ | Foundation and line parser | done |
| ~~F1~~ | Connection, session model, event bus | done |
| **F2** | Text widget and window frame | **current** |
| F3 | Daily driver | |
| F4 | DCC and CTCP → v0.1 | |
| F5 | The mSL scripting engine | started: aliases, events, variables, timers |
| F6 | Theme, icons, packaging | |

## Building

```sh
cmake -S . -B build -DMIRACLE_WERROR=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

Qt 6 (`qt6-base-dev`) is needed for the transport and the applications. The
protocol core needs nothing but CMake and a C++20 compiler, and can be built
alone with `-DMIRACLE_BUILD_QT=OFF` — which is also how the sanitizer CI job
runs.

## Versions

`project(VERSION)` in the top-level `CMakeLists.txt` is the only place a
version number is written. CMake generates `miracle/version.h` from it, and
`--version`, the About box and the Debian package all read that — a number
that appears in two places is a number that will disagree with itself.

Builds between releases carry a pre-release suffix, the commit's date, and
the commit itself: `0.1.0-dev.20260908120618 (g1a2b3c4)`. Clearing
`MIRACLE_VERSION_PRERELEASE` makes a release build. The Debian version spells
the suffix with a tilde, `0.1.0~dev20260908120618`, because dpkg orders `~`
before everything, so a development build never looks newer than the release
it precedes.

The date is what lets one dev build upgrade to the next: without it every
`0.1.0~dev` is the same version to apt, and Update Manager would never offer a
newer build. It is the commit's own date in UTC, not the wall clock at build
time, so rebuilding a commit reproduces its version rather than minting a new
one — and a later commit always sorts newer.

Changes are recorded in [CHANGELOG.md](CHANGELOG.md).

What the client assumes about the network, what it stores and how, and where
to report a vulnerability are in [SECURITY.md](SECURITY.md).

## Packaging

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DMIRACLE_BUILD_TESTS=OFF
cmake --build build-release -j"$(nproc)"
cd build-release && cpack -G DEB
```

The package installs both binaries, the `.desktop` entry and the full
hicolor icon set, takes its Qt dependencies from `dpkg-shlibdeps` rather than
a hand-maintained version range, and *recommends* `oidentd` rather than
depending on it — the client runs fine without one, it just gets a `~` in
front of its user name. `MIRACLE_PACKAGE_MAINTAINER` sets the Debian
maintainer field if someone else ever builds the package.

### FreeBSD

The `.deb` is a Linux binary, so FreeBSD builds the same release from source.
`packaging/make-source-tarball.sh` packs HEAD into
`miracleirc-<version>.tar.gz` with `miracleirc.latest` beside it (name and
SHA-256). On the CDN all three go to `/srv/cdn/files/freebsd/`, the installer
as `install-miracleirc.sh`, with `cdn-publish --freebsd`. On the FreeBSD side:

```sh
fetch -o - https://cdn.thern.io/files/freebsd/install-miracleirc.sh | sh
```

It installs `qt6-base`, `cmake-core`, `ninja` and `pkgconf` with `pkg`,
checks the tarball against `miracleirc.latest`, builds, and installs to `/usr/local`.
Running it again updates; `sh install-miracleirc.sh --uninstall` removes what it
installed. The client's own update check is Linux-only, since what it installs
is the `.deb`.

## Trying it

```sh
build/apps/miracle/miracle irc.libera.chat -n yournick -c '#somechannel'
```

There is also a headless client, which stays in the tree permanently because
it is the fastest way to see what the server actually said:

```sh
build/apps/miracle-cli/miracle-cli irc.libera.chat -n yournick --raw
```

Both take `/join`, `/part`, `/msg`, `/me`, `/nick`, `/topic`, `/names`,
`/query`, `/whois`, `/clear`, `/close`, `/quit` and `/raw <line>`.

## Layout

```
libmiracle/          protocol core — pure C++, no Qt, no I/O
  include/miracle/   public headers
  src/               implementation
libmiracle-net/      the transport — the only code that owns a socket
libmiracle-gui/      widgets: chat view, nick list, edit box, main window
apps/miracle/        the client
apps/miracle-cli/    headless client
tests/               unit tests and the small harness they run on
```

## The chat view

`ChatView` is written rather than assembled from `QTextEdit`, because a chat
window is not a document: lines only ever arrive at the end, the oldest are
discarded, and every line can carry its own colours per character. QTextEdit
keeps a full document model and re-lays it out on change — the wrong shape and
the wrong cost, so a busy channel would spend its time in the widget rather
than in the client.

Only the lines intersecting the viewport are laid out and painted, so painting
cost tracks window height rather than scrollback depth. Heights are cached per
line and computed once on arrival.

**The known limit**, stated rather than hidden: a width change invalidates
every cached height and costs one layout pass over the whole scrollback. At
the default 5000-line limit that is a few tens of milliseconds and
unnoticeable while dragging a window edge. It is linear, so a scrollback of
hundreds of thousands would need a chunked height index — deliberately not
built, because it is real complexity for a case nobody has asked for yet.

### The one rule about libmiracle

**It never gains a dependency on Qt or on any I/O facility.** Data in, data
out. This is what makes the entire IRC wire format testable without opening a
socket or creating a widget, and it is the reason the test suite runs in
milliseconds. Everything that needs a socket belongs in the layer above.

## What libmiracle does today

`parse()` turns a protocol line into a `Message`; `serialize()` turns it back.
Between them they cover RFC 1459/2812 as extended by IRCv3 message tags:

```cpp
#include "miracle/parser.h"

const auto result = miracle::parse(
    "@time=2026-08-19T18:00:00.000Z :jonaz!~j@host PRIVMSG #linux :hello");

if (result.ok()) {
    const miracle::Message& msg = result.message;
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

