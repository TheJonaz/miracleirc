# Security

## Reporting a problem

Please report anything that looks like a vulnerability privately, not in a
public issue: use **Report a vulnerability** under the repository's
*Security* tab on GitHub, or write to <info@thern.io>. Say what you did, what
happened, and which version (`miracle --version`) it was. You will get an
answer, and credit in the changelog if you want it.

Fixes land in the newest release; older builds are not patched.

## What the client assumes

An IRC client reads text from strangers all day. MiracleIRC treats everything
that arrives from the network — messages, nicks, topics, CTCP, DCC offers,
server replies — as untrusted, and these are the lines it holds:

- **Nothing a stranger says is ever run.** `/on TEXT` handlers and aliases
  are split into commands as *you* wrote them; what somebody said is only
  ever filled in as an argument.
- **Nothing a stranger says is rendered as markup.** The chat view draws
  plain text with IRC formatting; dialogs and notifications are plain text.
- **Only `http`, `https`, `ftp`, `irc`, `ircs`, `gopher` and `mailto` links
  are clickable.** `file:`, `javascript:` and the rest are never links.
- **Outgoing lines cannot carry a line break**, so text that is echoed back
  (a CTCP PING, say) cannot smuggle a second command to the server.
- **Automatic CTCP replies are rationed**, so a burst of requests cannot get
  you dropped for flooding.
- **A TLS certificate that does not verify stops the connection** until you
  have looked at it. "Always trust" remembers that exact certificate for that
  host; a different certificate is a new question.
- **A DCC offer always asks first**, never writes anywhere you did not pick,
  and never writes more than the size you agreed to.

## What you should know

- **Passwords are stored in plain text** in the configuration file
  (`~/.config/MiracleIRC/MiracleIRC.conf` on Linux), readable only by your
  user. There is no keyring integration yet. The media-host token lives there
  too.
- **Without TLS, everything is sent in the clear** — including a server
  password or SASL login. Use TLS (the default, port 6697) wherever the
  network offers it.
- **DCC is unencrypted and unauthenticated**, as the protocol always was: a
  file you offer goes to whoever connects to the port first, and an offer
  reveals your address to the person you send it to.
- **Logs** (off by default) are plain text under the configuration folder,
  readable only by your user.
- **Uploads go to the media host in Settings → Media.** A screenshot, a
  pasted picture or a chosen file is sent there as soon as you ask for it.
- **The built-in updater** (Debian/Ubuntu) reads the apt repository's package
  index over HTTPS, downloads the package it names from the same host, checks
  it against the SHA-256 in that index, and installs it with `pkexec` after
  showing the command. It trusts the HTTPS connection to the repository; it
  does not check the repository's signature the way `apt` itself does. If you
  would rather rely on that signature, add the repository to apt and update
  with `apt upgrade` instead.
- **Scripts are yours.** A script runs with everything the client can do, in
  your name. Load only scripts you have read or trust. The engine makes sure
  that what people say is only ever text — a script is parsed once, when it
  is loaded, and evaluating `$1-` or `%var` never produces code, so there is
  no `$eval` and `/timer` takes code rather than a string. But a handler that
  passes what people say to a command — `/raw $1-`, for instance — does
  exactly that. Write them with the same care as a shell script that reads
  its input from the internet.
