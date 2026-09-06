# Changelog

Notable changes, newest first. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions
follow [semantic versioning](https://semver.org/spec/v2.0.0.html).

The version in `project(VERSION)` is the only place a number is written; the
build derives everything else from it, including the Debian version, where
the pre-release suffix is spelled `~dev` so that `0.1.0~dev` upgrades cleanly
to `0.1.0`.

## [Unreleased] — 0.1.0-dev

Working towards 0.1.0, which lands with F4.

### Added

- **Settings**, under View, with an ident (RFC 1413) page: reports whether a
  daemon is installed, whether its unit is enabled and running, and whether
  anything is actually listening on port 113, and offers to install or enable
  one through `pkexec`. The command it will run is shown before it runs.
- **About**, under Help, with the version, the build it came from, the Qt and
  TLS versions, and a button that copies all of it for a bug report.
- **A certificate dialog.** A server certificate that does not validate is
  now a question — Trust or Don't trust, with the subject, issuer, validity
  and SHA-256 fingerprint on screen — instead of a silent failure. A trusted
  certificate is remembered for the rest of the session, keyed by host *and*
  fingerprint.
- **A connect timeout**, 20 seconds, covering the TLS handshake, so a dead
  round-robin address reports itself instead of hanging.
- **`/help`**, which the input box had been promising all along.
- **An application icon**, drawn from scratch, and a `.desktop` entry.
- **A Debian package**, built with `cpack -G DEB` from a Release tree.

### Changed

- **`/whois` answers in the window it was asked from**, formatted from the
  numerics rather than printed as bare server text, instead of landing in the
  status window.
- **The Connect dialog takes a port and a TLS choice**, and `/server` accepts
  `host[:port]`, a bare port, `-plain` and `-insecure`.
- **Help → Commands** shows the same list as `/help` rather than its own,
  which had already fallen behind.
- The project is now **MiracleIRC**, throughout: namespace, directories,
  include paths, CMake targets and binaries.

### Fixed

- A connection attempt left in `SYN-SENT` against a dead address is now
  aborted before the next one starts, rather than racing it.

## [0.0.1] — the F0–F2 groundwork

- F0: project skeleton and the IRC line parser.
- F1: connection, session model and the event bus.
- F2: text widget and window frame.
