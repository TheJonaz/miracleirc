// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace miracle::gui {

/// Turns a text file, as read from disk, into the lines to send when it is
/// played into a channel — ASCII art, mostly, which is why the decoding takes
/// some care.
///
/// The bytes are read as UTF-8 when they are valid UTF-8. When they are not,
/// an .nfo or .diz file is taken to be code page 437, the DOS character set
/// its box drawing and shading blocks were drawn in, and anything else as
/// Latin-1, which is what an older Swedish text file usually is. mIRC's own
/// colour and style codes are control bytes and pass through untouched.
///
/// Tabs become spaces at eight-column stops, since every client draws a tab
/// differently and art depends on its columns. A blank line becomes a single
/// space: IRC has no empty message, and dropping the line would close up the
/// picture. Trailing blank lines are dropped.
[[nodiscard]] QStringList asciiPlayLines(const QByteArray& bytes, const QString& fileName);

}  // namespace miracle::gui
