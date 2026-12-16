# Changelog

Notable changes, newest first. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the versions
follow [semantic versioning](https://semver.org/spec/v2.0.0.html).

The version in `project(VERSION)` is the only place a number is written; the
build derives everything else from it, including the Debian version, where
the pre-release suffix is spelled `~dev` so that `0.1.0~dev` upgrades cleanly
to `0.1.0`.

## [Unreleased] — 0.11.0-dev

Working towards 0.11.0.

### Security

A review of everything the client does with what arrives from the network,
ahead of the first public release. [SECURITY.md](SECURITY.md) says what the
client assumes and how to report a problem.

- **What somebody says can no longer run as a command.** An `/on TEXT`
  handler filled in `$1`, `$nick` and the rest *before* it was split into
  commands, so a line such as `hello | /quit` — or `| /dcc send them
  ~/.ssh/id_rsa` — said by anyone a handler matched was carried out as part of
  the script. Scripts and aliases are now taken apart as they were written,
  and what was said is only ever an argument.
- **Outgoing lines cannot carry a line break.** A carriage return inside a
  CTCP PING token was echoed straight back, and on a server that ends a line
  at a bare CR the rest of the token ran as a command from us. CR, LF and NUL
  are removed from everything sent.
- **Automatic CTCP replies are rationed** — four at once, then one every two
  seconds — and a PING token is echoed only up to 64 bytes. A burst of
  requests could previously have the server drop the client for flooding.
- **DCC**: a transfer that ended while another dialog was open could touch
  memory already freed; offers pointing at port 0, a port below 1024 or
  address 0 are refused; one offer is asked about at a time instead of a
  dialog each; the question is plain text, so a file name cannot dress it up;
  and no more is written than the size that was accepted.
- **The updater** downloads into a private folder instead of a predictable
  name in `/tmp`, where another user of the machine could have swapped the
  package before it was installed as root. It now refuses an update address
  that is not https, a package on a different host than the index, and an
  index with no SHA-256 — which used to be installed unchecked.
- **The link a media host answers with** must be an http(s) address; anything
  else could have been run as a command when "send at once" was on.
- **Desktop notifications** escape markup, so a message cannot put a link or
  a remote image into the popup.
- **The settings file is readable by its owner only.** It holds server, SASL
  and oper passwords in plain text and was created world-readable; it is
  closed on every start, so a file from an older build is put right too.
- **Logs** are created readable by their owner only, and a log cannot be
  named `.` or `..`.
- The autostart entry quotes the path it starts; the Android app is excluded
  from backups, since its settings hold passwords; the binaries are built
  position-independent with stack protectors, hardened libstdc++ assertions
  and full RELRO (`MIRACLE_HARDENING`, on by default).

### Added

- **Asking the server, and more operator commands.** `/motd`, `/lusers`,
  `/version`, `/admin`, `/info`, `/time`, `/map`, `/rules`, `/credits`,
  `/license`, `/botmotd`, `/helpop`, `/who`, `/userhost`, `/userip`, `/ison`,
  `/knock`, `/silence` and `/setname` now reach the server instead of
  answering "Unknown command". For operators, from UnrealIRCd's list:
  `/tempshun`, `/spamfilter`, `/rmtkl`, `/dccdeny`, `/undccdeny`,
  `/jumpserver`, `/sethost`, `/setident`, `/opermotd`, `/addmotd`,
  `/addomotd`, `/sdesc`, `/smodule` (MODULE), `/mkpasswd` (password starred
  in the echo), `/tsctl` and `/dns`. From ircd-ratbox: `/adminwall`,
  `/adminkline`, `/admindline`, `/adminresv`, `/gungline`, `/unreject`,
  `/testgecos`, `/chantrace`, `/masktrace`, `/modlist`, `/modload`,
  `/modunload`, `/modrestart`, `/uhelp`, and for users `/users`, `/accept`,
  `/monitor`, `/cnotice`, `/cprivmsg`. `/help` lists both groups.
- **An Oper menu** in the menu bar: server questions for everyone, and once
  the server says you are an operator, Messages, Bans, Users, Stats and
  Server. Anything that needs a name or a reason is drafted into the input
  line, not sent. The nick list's Oper menu gains Shun, Temporary shun, Force
  part and join, Change nick and host, and USERIP.

- **Feedback, beside Notes.** The Notes window has a second tab: a list of
  ideas and suggestions of its own, kept in `feedback.txt` beside
  `notes.txt`, each with a checkbox. *Send checked...* opens a new issue on
  the GitHub tracker in the browser, filled in with the ticked lines; nothing
  leaves the machine until Submit is pressed there. The notes themselves are
  never part of it.

- **Scripting.** A language in the shape of mIRC's, in script files:
  aliases (`alias -l` for local ones, usable as `$identifiers` with
  `/return`), events (TEXT, ACTION, NOTICE, JOIN, PART, KICK, QUIT, NICK,
  TOPIC, OP, DEOP, VOICE, DEVOICE, MODE, INPUT, CONNECT, DISCONNECT, START,
  EXIT, LOAD, UNLOAD and `raw`, with wildcard or `$` regular-expression
  matches), local and global variables, `if`/`elseif`/`else`, `while` with
  `break` and `continue`, `/timer`, `/halt` and `/haltdef`, and some seventy
  identifiers — `$calc`, `$gettok` and the token family, `$iif`, `$regex`,
  `$nick(#,N)` and more. A script editor opens with Alt+R; `/load`,
  `/unload`, `/reload` and `/scripts` manage the scripts folder, and loaded
  scripts come back at the next start. Global variables are saved to an
  owner-only file. `//command` works out identifiers before running it, as
  in mIRC; `//` before anything that is not a command still escapes the
  slash. The engine lives in libmiracle with no Qt, parses a script once
  when it is loaded, and never turns evaluated text into code: what someone
  says can be an argument and nothing else. A runaway loop is stopped after
  a million steps instead of freezing the client. Aliases and handlers typed
  with `/alias` and `/on TEXT` now run on the same engine, and work as
  before.
- **FiSH encryption**, compatible with FiSH-irssi, mIRC's fish10, HexChat and
  WeeChat's fish.py. `/setkey [#channel|nick] <key>` encrypts what you say
  there, and lines that arrive in FiSH form are decrypted before anything
  else sees them — highlights, `/on TEXT` and the log all get the plain text.
  Messages, actions, notices and topics are covered; a line starting with
  `+p ` goes out in the clear. CBC is the default, `ecb:` in front of a key
  picks the old mode, and either is read whatever the key says. `/keyx <nick>`
  agrees on a key with DH1080, and answers someone else's exchange by itself.
  `/delkey` and `/showkey` do what they say; a bare `/setkey` lists who has a
  key. Encrypted lines carry a padlock. Keys are kept per network in the
  owner-only settings file. Blowfish, SHA-256 and the 1080-bit arithmetic are
  written in libmiracle and tested against published vectors and an
  independent implementation. Long lines are split so that nothing is cut.
  FiSH is a **module**: off until switched on under Settings → Modules or
  with `/module load fish`, and left out of the build entirely with
  `-DMIRACLE_FISH=OFF`. Without it ciphertext is shown as the `+OK …` it is
  and key exchanges are never answered.
- **Modules.** A session takes modules that sit between it and the wire and
  may rewrite what is sent and what arrives before anything else sees it.
  `/module` lists them, `/module load|unload <name>` switches one on or off
  on every network at once.
- **A Transparent theme**, under Settings → Themes and as `--transparent`:
  every panel is smoked glass over the desktop, at most 55% solid, with
  near-white text and bright per-nick colours that stay legible over any
  wallpaper. The transparency sliders still work beneath it; a slider set
  lower than 55% wins.
- **Play a text file into a channel.** Right-click a channel's or query's
  scrollback and pick *Play Text File…*: ASCII art and all, sent in one go so
  the picture lands whole. Through a bouncer that is safe, since ZNC paces it
  to the network; for a strict server, `play/delayMs` in the config sends a
  line at a time instead (250 ms or more), and the same menu then stops it.
  UTF-8 is read as UTF-8, `.nfo` and `.diz` as code page 437, anything else
  as Latin-1.
- **`/links`** lists the servers linked to the network, each with what it is
  linked through, its hop count and its description.
- **FreeBSD.** `packaging/freebsd/install.sh` builds and installs the client
  from a source tarball on the CDN, made by
  `packaging/make-source-tarball.sh`, and can update or uninstall it. On
  FreeBSD the ident page offers `pkg install oidentd` and finds a daemon on
  port 113 with `sockstat`. The self-updater, which installs the `.deb`, stays
  on Linux.
- **MiracleIRC for phones** (`apps/miracle-mobile`). A Qt Quick client for
  Android, with iOS prepared, on the same libmiracle and libmiracle-net as the
  desktop. It has every network in one list with unread counts, channels and
  private messages, mIRC colours, clickable links and channels, a member list
  with op, voice and kick, nick completion, and the everyday commands.
  On Android, a foreground service keeps the connections up while the app is
  out of sight, and a mention or a private message arrives as a system
  notification. Back sends the app to the background rather than quitting. On a
  tablet, or a phone turned sideways, the window list stays open beside the
  chat. `apps/miracle-mobile/build-android.sh` builds and signs the APK.
  On iOS the app builds but has no notifications yet. iOS also pauses a
  backgrounded app's sockets, so a bouncer is the way to stay present there.
- **Op for an IRC operator who asks.** Under IRC → Auto op/voice: name a
  word (`operit` by default) and the channels it works in, and when someone
  says it there while you hold op, a quiet WHOIS asks the server whether they
  are an IRC operator (numeric 313). If they are, they get +o; if not, a line
  in the channel says so. The WHOIS itself is not shown, unless you asked for
  one about the same person.
- **Operator commands**: `/oper`, `/kill`, the bans — `/kline`, `/gline`,
  `/dline`, `/zline`, `/gzline`, `/xline`, `/resv`, `/shun` and their
  `/un…` — the walls (`/wallops`, `/operwall`, `/globops`, `/locops`), the
  `/sa…` and `/chg…` family, `/stats`, `/trace`, `/etrace`, `/testline`,
  `/testmask`, `/rehash`, `/squit`, `/set`, and `/die` and `/restart`,
  which ask first. Server CONNECT and CLOSE are `/sconnect` and
  `/closeunreg`, since `/connect` and `/close` were taken. Arguments go in
  the order you type them — ratbox, charybdis and solanum put a ban's
  duration first, Unreal and InspIRCd after the mask, and both work — and
  a reason of several words arrives whole. What went out is echoed, with an
  `/oper` password starred out. Listed under `/help`.
- **An Oper section on a nick's menu** once the server says you are one:
  Kill, K-line and G-line on their host, put in the edit box for a reason
  and a duration rather than sent from one click.
- **A binary translator.** A line written in ones and zeros —
  `01101000 01101001` — is shown with what it says after it, `(hi)`, in
  grey. `/binary <text>` sends your own that way, over several lines when
  it is long. Under Settings → IRC → Messages, on by default.
- **Nicks named in a line are clickable**, as the one at its start is: a
  click on someone in the channel, or the person in a query, opens their
  menu. With a nick palette they wear their own colour.
- **CTCP and private notices land in the window in front**, where they are
  seen — who asked for your VERSION, and someone's `/notice` to you. The
  server's own notices stay in the status window. Each can be turned back
  off under Settings → IRC → Messages.
- **Notifications have one switch for all of it**, under View →
  Notifications and Settings → General, with the desktop popup and the
  sound as their own switches beneath it. The sound used to be tied to the
  popup.

- **Saved networks in the Connect dialog.** A Network row at the top picks
  one — every field fills in, login and password included — and Save keeps
  what the fields hold under a name, so two ZNC users, or one user's two
  networks, are two entries to pick rather than fields to retype. It is the
  server list's list, so a network's auto-join and perform come along.
- **Highlight settings**, under Settings → IRC → Highlight: your own nick
  can be switched off, and any other words added. Matched as whole words, so
  `jon` is not mentioned by `jonas`. An action that names you counts now too.
- **Highlighted lines stand out in the scrollback**, on a band of the
  mention colour with a bar down the left edge, not only in the server list.
- **An ignore list in Settings**, under IRC → Ignore, laid out like the
  auto op/voice list: masks, Add and Remove. It is the list `/ignore` edits
  and a nick's Ignore adds to.
- **Auto-op and auto-voice on a nick's menu**, under Op/Voice, made for
  `*!*@host` when the host is known and for this channel.
- **Joins show user@host** — `fred (fred@example.net) has joined #chan` —
  with a switch under Settings → General to turn it off.
- **A nick in the scrollback is a left-click away** from its menu, as well as
  a right-click, and wears the hand cursor to say so.
- **A little air around a whois**, half a line before and after, so the
  answer reads as a block rather than running into the conversation.
- **The window in front is framed in the server list** as well, with the
  same thin line in the selection colour.
- **A right-click menu in the server list**: Leave for a channel, Close for a
  query, Disconnect and close for a network.
- **Auto-op and auto-voice by hostmask.** A list of standing instructions:
  when someone whose `nick!user@host` matches joins a channel you hold op in,
  they are given the mode. `/autoop <mask> [#channel]` and `/autovoice`
  likewise, `-r` to take one off, bare to list; or Settings → Auto op/voice,
  which is the same list with a table and two buttons. Typing one in a
  channel scopes it to that channel; `*` in the channel means everywhere.
  Nothing is sent where the client holds no op — a halfop may voice but not
  op, and anyone who already holds the mode, or better, is left alone.
- **The window in front says so**, with a one-pixel line in the theme's
  selection colour around its edge. It reads best where it is needed most —
  tiled or cascaded windows, where several are visible at once and the frame
  the style draws is easy to miss.
- **Share a screenshot or a file**, from a button on the toolbar: pick a
  region of the desktop, grab the whole thing, grab this window, or choose a
  file. It goes to a media host and the link lands in the edit box, ready to
  send with a caption around it. Pasting a picture into the edit box does the
  same, which is how most screenshots arrive. The host is
  media.thern.io by default — the one NorthernIRC uses — but the endpoint,
  token and field name are settings under Settings → Sharing, so anything
  that takes a multipart POST and answers with a URL will do.
- **A close mark on each network** in the server list, beside the one on each
  window: it says goodbye, drops the connection and takes the network's
  windows with it. The last network is emptied rather than removed — the
  client needs somewhere to report the next failure.
- **Three activity colours in the server list.** A channel someone has
  spoken in goes red, one where only events have happened goes blue, and one
  where your own nick was said goes orange. The mark only ever rises, so a
  mention followed by a join still reads as a mention, and it clears when you
  look at the window — including when you come back to the client and the
  channel is already in front. All three colours are editable under Settings
  → Display → Colours.
- **Nicks in the scrollback are handles.** Right-clicking the `<nick>` on a
  line offers what the member list offers: a query, a whois, op and voice,
  CTCP, kick, ban, kick-and-ban, ignore. The two menus are built from one
  function, so they cannot drift apart.
- **`/ban`, `/unban` and `/kickban`.** A bare nick becomes `nick!*@*` — the
  narrowest mask that matches the person rather than their host; anything
  already shaped like a mask is left alone. `/kickban` bans first and kicks
  second, so there is no gap to walk back through.
- **A cog on the topic bar**, which opens the topic seeded with what it says
  now — a small correction is a small edit rather than retyping the line.
- **A close mark on every window**, in the server list and on the channel
  window's own topic bar. A channel you are still in is parted first; a query
  or a channel you have already left just closes.
- **Logging you can aim.** Channels, private queries and server windows are
  three switches under Settings → General, all on once logging is, with the
  folder shown and a button that opens it.
- **A notepad, on the toolbar.** A scratch pad for whatever is worth keeping
  from a conversation — a nick, a command, a line to come back to. It writes
  to `notes.txt` beside the configuration as you type, rather than on a Save
  button, and shows the path as a link with a Copy path button next to it, so
  the file can be opened or handed to something else without going hunting.
  It remembers its size and place, and is modeless: notes are something you
  keep open beside a window, not a dialog you dismiss.
- **The window comes back where it was left.** Position, size and the screen
  it was on are saved when the client closes and restored before it is shown,
  along with the toolbar's place. A first run still opens at the old default.
- **Start with the session.** A box under Settings → General writes a desktop
  entry to `~/.config/autostart`, pointing at the client actually running —
  a build from the tree starts that build, a packaged one its own. Unticking
  removes the file; the box reflects whether it is there, not a setting.
- **A font of your choosing.** Settings → Display lists every font installed,
  with a size beside it. The choice sits on top of the theme rather than
  inside it, so switching theme keeps it, and "Use the theme's font" hands it
  back.
- **A transparency slider per panel.** The server list, the chat window and
  the member list are set separately under Settings → Display, from 30% to
  100% each; the edit box follows the chat window, since they are one window.
  A client that had the old single setting keeps it, applied to all three.
- **A channel-list window.** The Channel list button now opens a proper
  window — filterable by name or topic, sortable, busiest first — that a
  `/list` fills as its replies stream in; double-click a row to join. It is
  modeless, so the reply can arrive and be browsed without freezing the
  client.
- **AppStream metadata**, so Software Manager and GNOME Software list the app
  as **Miracle IRC** with its summary and description, tied to the desktop
  entry and the `miracleirc` package.
- **A toolbar of icons**, in mIRC's spirit and drawn from scratch: Connect
  (a lightning bolt that turns to a stopped bolt for Disconnect once a session
  is up), Options, Channel list (a `/list`), and Favourites — a dropdown of
  saved channels kept in the settings, joined on click, with the current
  channel addable and any removable. The bare **Join** and **Part** text
  buttons are gone.
- **A quiet update check.** A few seconds after start the client asks the CDN
  whether a newer build exists and, if one does, shows a clickable mark in the
  status bar — never a popup. Clicking it downloads the package (progress in
  the mark itself), verifies it against the checksum the manifest names,
  installs it through `pkexec`, and only then asks the one question worth a
  dialog: restart now to run it? A client that is current, or that cannot
  reach the CDN, shows nothing. The channel is `MIRACLE_UPDATE_URL` when set.
- **A full command set.** The client now understands the everyday mIRC
  commands: `/away` and `/back`, `/kick`, `/mode`, `/op` `/deop` `/voice`
  `/devoice`, `/invite`, `/notice`, `/list`, `/whowas`, `/ctcp`, `/ping`,
  `/say`, `/describe`, `/amsg` and `/ame`, `/hop`, `/partall`, `/disconnect`,
  and the usual aliases (`/k`, `/w`, `/leave`, `/cycle`, `/quote`, `/exit`).
  They live in one table that both the dispatcher and `/help` read, so a
  command that exists is documented and one that is documented exists.
- **IRCv3 capability negotiation.** `CAP LS 302` now opens registration, and
  the client requests `multi-prefix`, `userhost-in-names` and `cap-notify`
  when they are offered — the only ones something acts on — handling the
  multiline LS, ACK, NAK, and mid-session NEW and DEL. A server that does not
  speak CAP is unaffected. NAMES replies keep every prefix a user holds and
  fill in user and host when the server sends them.
- **An mIRC theme**, under View and as `--mirc`: black on white with the
  event colours taken from mIRC's own sixteen, measured from a running
  instance rather than guessed.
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

- **A new private message opens behind the window you are in**, rather
  than taking the edit box away mid-sentence. The server list shows it with
  the number of lines waiting — `bob (3)`. Settings → IRC → Messages brings
  the old way back.
- **No close mark on channels in the server list.** One stray click beside a
  name should not be what leaves a channel; it is on the right-click menu
  now, and on the channel's own topic bar. Networks keep theirs.
- **Settings groups Highlight, Auto op/voice and Ignore under IRC.**
- **Connect opens a dialog shaped like mIRC's**: nickname, an alternative,
  real name, and the address for ident, over a server field, with Connect and
  OK / Cancel / Help beneath. The server field carries port and TLS the way
  mIRC's does — `host`, `host:6667`, or `host:+6697` where the `+` means TLS.
  The identity is applied to the session and remembered, and the last servers
  fill the drop-down. The button no longer connects straight to the last
  server; it opens this, prefilled. The port and SSL/TLS also have their own
  controls now — toggling TLS swaps the port between 6697 and 6667 — and a
  host pasted with a `:port` is split into them.
- **Settings is laid out like mIRC's Options**: a category tree on the left
  (Identd under Connect, Themes under Display), the page on the right, and
  OK / Cancel / Help along the bottom — Cancel undoes a theme picked live.
- **The mIRC theme uses Fixedsys at 9pt**, mIRC's own default, with a
  fixed-pitch fallback where Fixedsys is not installed. Dark and Light keep
  the system's monospace face.
- **The update check also runs once an hour**, not only at startup, so a client left running for days learns about a new build without a restart. It stays silent unless it finds one.
- **The update check reads the apt repository's Packages index** — the same
  source apt uses — instead of a hand-maintained manifest, so it can no
  longer drift out of sync, and it offers an update only for a genuinely newer
  version (a higher release, or the same one built later), never a merely
  different or older build.
- **The last server is remembered**, so Connect reconnects to it straight
  away instead of asking again; File → Connect… still changes it.
- **The edit box keeps the focus.** Switching windows, or clicking in one,
  leaves the caret in the edit box ready to type; a click that draws no
  selection in the scrollback returns focus there rather than stranding it.
- **Themes moved into Settings**, on their own tab, and the chosen one is
  remembered across launches. They are no longer loose in the View menu.
- **Joining a channel reads more plainly.** Your own join is now
  "Joined #channel at <date time>" rather than your nick and host, which you
  already know; the topic shows on one line with who set it, and when, on the
  next.
- **The member list is coloured by rank** (in every theme, and black-on-white
  in the mIRC one): a plain member is the window's foreground — black under
  mIRC — voice is blue, op and halfop are green, and the operator/service
  ranks a network hands out, owner and admin, are purple.
- **The QUIT signature uses the short version** — `Miracle IRC 0.1.0-dev - …`
  — without the build date, which is noise on a line a whole channel reads.
- **The application presents itself as "Miracle IRC"** — spaced and
  capitalised — wherever it speaks for itself: the in-app update mark and
  restart prompt, the desktop entry's name, and the lead of the package
  synopsis that apt tools and Update Manager show. The binary stays `miracle`
  and the package `miracleirc`, lower case as those namespaces require.
- **A dev build's version now carries its commit date**, e.g.
  `0.1.0~dev20260908120618`, so that one dev build sorts newer than the last
  and apt — and Update Manager — will offer it as an upgrade. It is the
  commit's own UTC date, not the build clock, so rebuilding a commit
  reproduces its version. Still below `0.1.0`, which lands at F4.
- **The application icon** was redrawn: the channel hash cut large into the
  dark tile, with the spark struck into the corner and the speech bubble
  dropped, so the mark stays legible down to 16px.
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

- **ASCII art was underlined as channel links.** Any run starting with `#`
  — `#####.....` in a picture, a `#!#!` divider — was taken for a channel.
  A channel name now needs a letter or digit in it; `#c++` and `#1` still
  link.
- **Someone who joined turned up at the bottom of the member list**, out of
  order until the next `/names`, and a nick change left the person where the
  old name had sorted. Both now take their place in the order.
- **A connection that had gone dead stayed "connected"** until you typed
  something. When the network disappears without the server closing the
  connection (wifi gone, router rebooted), the client now notices: after 60 s
  with nothing received it sends a PING, and if nothing comes back within
  30 s it gives up on the connection and reconnects. After a reconnect it
  rejoins the channels that were open.
- **A channel you had left came back on the next start**, most noticeably
  through a bouncer. The list of networks and channels to restore was only
  written when the client closed cleanly. It is now written every time you
  join, part or get kicked, so a client that is killed or crashes no longer
  brings back a list from days ago.
- **`/ban *amelia@host` set `amelia!*@host`.** The server filled in the
  missing nick part itself and got it wrong. The client now completes the
  mask (`*!*amelia@host`; a `nick!user` gets `@*`), and `/ignore` and
  `/autoop` do the same.

- The topic bar above a channel showed colour and bold codes as boxes. It
  now shows the plain text, and the topic editor still gets the codes.

- **A notice or CTCP from another network ended up in its status window
  even with "show in the window in front" switched on.** The window in front
  only counted if it belonged to the same network, and with several networks
  open it usually does not. The line now goes to the window in front whatever
  its network, marked with the network it came from — `[IRCnet]`.
- **Leaving a channel sometimes did nothing.** The window waited for the
  server to confirm the part, and a bouncer answers a part for a channel it
  is not in itself — one it could not join, or on a network it is not
  connected to — by forgetting it without a word. The window now closes when
  you leave, and the channel is forgotten so it is not rejoined next time.
- **Closing a window no longer scatters the rest.** Taking the maximised
  window out of the MDI area drops every other window back to the small
  geometry it was born with, so closing a channel left what remained as a
  handful of little frames — a quartered window where there had been one.
  The client now chooses the window that takes over itself — the one used
  last, rather than whichever QMdiArea picks, which could be another
  network's status window — and keeps it at full size, checking again once
  QMdiArea has finished its own reshuffle. A deliberate Window → Tile or
  Cascade still stands, until a window is maximised again.
- **A restored session no longer joins every network's channels on one of
  them.** Only the host, port and password were written down for each open
  network, and a bouncer picks the network from the login it is given — so
  two networks saved with the same password came back as two connections to
  the same network, each then joining its own saved list there. The identity
  a network was dialled with is now saved alongside its credentials, and the
  name it called itself is saved too: a connection reaching a different
  network than the one a list was saved for rejoins nothing and says so,
  naming the field to set. The check waits for ISUPPORT, since a server has
  not said what it is called when registration completes.
- **Tab completion never ran.** Qt spends Tab on focus navigation inside
  `QWidget::event()`, before `keyPressEvent` is ever reached, so the edit box
  was never told about the key it was waiting for. Typing `Jo` and pressing
  Tab now cycles Jonaz, Jonathan, Joakim as it was always meant to.
- **Your own nick wears its `@` or `+`.** Everyone else's line carried the
  status prefix they hold in the channel; the echo of your own did not,
  because it was built without looking your membership up. It is now built
  where every other line is, so `/me`, `/say`, a bare line and a script all
  get it alike.
- **A hostmask in a `/whois` is no longer a mailto link.** `user@host.tld` is
  an address everywhere else, and in a whois it is a hostmask nobody can
  write to. Lines the client builds out of server replies are no longer hunted
  for links.
- **`/whois` asks for the idle time.** It sent `WHOIS nick`, which a remote
  server answers without idle or signon time; it now sends `WHOIS nick nick`,
  the form that routes the question through the server the user is on.
- **The status bar stays solid.** It is chrome, not a panel, and was never
  meant to be see-through — but a window carrying an alpha channel paints no
  background of its own, and the bar did not fill one either, so the desktop
  showed through under the update mark, the server and the nick. It fills its
  own now.
- **The edit box and the member list are now translucent at all.** They took
  their alpha from the palette and blended onto whatever was beneath, and
  what was beneath — the MDI area's viewport, and the frame each window sits
  in — painted an opaque backdrop, so they came out solid however low the
  setting was. Both now composite their own background with Source, the way
  the scrollback always has, and the MDI viewport no longer fills behind the
  area it then paints itself.
- **The edit box takes its colours from the theme.** It was given a palette
  of its own to carry the transparency alpha, which stopped it following
  later application-wide palette changes — and the theme reaches the windows
  just before it sets that application palette. The status window's box was
  left the default light grey, which showed plainly the moment it became
  translucent.
- **Turning transparency on now actually makes the window transparent.** The
  alpha channel comes from the visual the native window is created with, and
  that cannot be changed afterwards — hiding and showing the window kept the
  24-bit visual it was born with, so the panels painted their alpha onto a
  window that could not be see-through, and the only visible effect was that
  everything went darker. The window is now destroyed and built again, at the
  same geometry, the first time the opacity is dropped below 100%. A client
  started with transparency already saved was always fine; it was the change
  from Settings that did nothing.
- **The server list no longer draws new names on top of old ones.** The tree
  claimed to paint every pixel of its viewport, so Qt skipped erasing it —
  but an item view paints only its rows, and nothing filled the background at
  all. A name that changed, such as the node renaming itself from the host
  dialled to the network it turned out to be, left the old text standing
  under the new one, on a bare black panel. The viewport now fills its own
  background from the theme, and neither it, the member list, the edit box
  nor the splitter claims a paint it does not make.
- **The QUIT message on close now actually reaches the server.** It was
  written to the socket buffer and then lost when the event loop stopped a
  moment later; the socket is now flushed on the way out. The client also
  leaves a signature — `Miracle IRC <version> - https://miracle.thern.io` —
  as its default QUIT reason when closing, disconnecting, or on a bare
  `/quit`; `/quit <reason>` still overrides it.
- A connection attempt left in `SYN-SENT` against a dead address is now
  aborted before the next one starts, rather than racing it.

## [0.0.1] — the F0–F2 groundwork

- F0: project skeleton and the IRC line parser.
- F1: connection, session model and the event bus.
- F2: text widget and window frame.
