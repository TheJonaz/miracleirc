// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>

namespace miracle::gui {

/// Help → About.
///
/// It states the version and the build it came from, because the first thing
/// worth knowing about a bug report is which binary produced it, and the
/// clean-room position, because that is the one thing about this project a
/// reader is most likely to want in writing.
class AboutDialog : public QDialog {
    Q_OBJECT

public:
    explicit AboutDialog(QWidget* parent = nullptr);
};

}  // namespace miracle::gui
