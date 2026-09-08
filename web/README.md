# web/ — the Miracle IRC homepage

A single self-contained page (`index.html`) — the project's landing page,
distinct from the CDN's auto-generated download page at
`cdn.thern.io/app/miracleirc`.

Deployed to `cdn.thern.io/miracle/`, and intended for `miracle.thern.io`
once that host exists. It is *not* part of the Debian package; it ships only
to the web root.

The channel window in the hero and the sixteen-colour band are built from the
same palette the client renders (see `libmiracle/src/palette.cpp`), so the
site and the app show the same colours.
