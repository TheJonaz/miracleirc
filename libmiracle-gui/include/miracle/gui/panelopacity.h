// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

class QSettings;

namespace miracle::gui {

/// How solid each translucent panel is, in percent; 100 is fully opaque.
///
/// The three are separate because they sit at different depths on the desktop:
/// the server list is a narrow column someone may want to read straight
/// through, the scrollback is where the text lives and usually wants the most
/// backing, and the member list is a strip that can afford to disappear. The
/// edit box follows the scrollback — it is the same window — and so does the
/// empty area behind the windows.
struct PanelOpacity {
    int serverList = 100;
    int chat = 100;
    int nickList = 100;

    [[nodiscard]] bool anyTranslucent() const noexcept {
        return serverList < 100 || chat < 100 || nickList < 100;
    }

    /// Reads the three from settings, each falling back to the single
    /// `panels/opacity` that came before them, so an existing setting is
    /// carried over rather than silently reset to solid.
    [[nodiscard]] static PanelOpacity load(QSettings& settings);
    void save(QSettings& settings) const;
};

}  // namespace miracle::gui
