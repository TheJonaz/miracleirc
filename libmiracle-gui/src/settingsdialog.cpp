// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/settingsdialog.h"

#include "miracle/gui/autorule.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTextStream>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <tuple>

namespace miracle::gui {

namespace {

/// A bare word is a nick; anything with the punctuation in it is already a
/// mask. The same rule the /ignore command uses, so the two lists behave
/// alike when you type a nick into either.
QString normalizedMask(const QString& raw) {
    QString mask = raw.trimmed();
    if (!mask.contains(QLatin1Char('!')) && !mask.contains(QLatin1Char('@'))) {
        mask += QStringLiteral("!*@*");
    }
    return mask;
}

/// The desktop entry a session reads to start something at login. The path is
/// fixed by the XDG autostart spec; the file is ours to write and remove.
QString autostartFilePath() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation))
        .filePath(QStringLiteral("autostart/miracleirc.desktop"));
}

bool autostartEnabled() {
    return QFileInfo::exists(autostartFilePath());
}

/// A path as the Exec key of a desktop entry wants it: quoted, with the
/// characters that mean something inside the quotes escaped, and '%' doubled
/// so it is not read as a field code. Unquoted, a path with a space in it
/// would start a different program with the rest as its arguments.
QString execQuoted(const QString& path) {
    QString out = QStringLiteral("\"");
    for (const QChar c : path) {
        if (c == QLatin1Char('"') || c == QLatin1Char('`') || c == QLatin1Char('$') ||
            c == QLatin1Char('\\')) {
            out += QLatin1Char('\\');
        } else if (c == QLatin1Char('%')) {
            out += QLatin1Char('%');
        }
        out += c;
    }
    return out + QLatin1Char('"');
}

/// Writes or removes that file. Returns an empty string on success, or what
/// went wrong — a read-only home, say — for the caller to show.
QString setAutostartEnabled(bool on) {
    const QString path = autostartFilePath();
    if (!on) {
        if (!QFileInfo::exists(path) || QFile::remove(path)) {
            return {};
        }
        return SettingsDialog::tr("Could not remove %1.").arg(path);
    }

    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return SettingsDialog::tr("Could not write %1: %2").arg(path, file.errorString());
    }

    // Exec points at the binary actually running, not a guess at where the
    // package put one: a client started from a build tree should start that
    // same build at login, and a packaged one its own /usr/bin path.
    QTextStream out(&file);
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Version=1.0\n"
        << "Name=Miracle IRC\n"
        << "Comment=An mIRC-shaped IRC client\n"
        << "Exec=" << execQuoted(QCoreApplication::applicationFilePath()) << "\n"
        << "Icon=miracleirc\n"
        << "Terminal=false\n"
        << "X-GNOME-Autostart-enabled=true\n";
    out.flush();
    if (file.error() != QFile::NoError) {
        return SettingsDialog::tr("Could not write %1: %2").arg(path, file.errorString());
    }
    return {};
}

}  // namespace


SettingsDialog::SettingsDialog(QWidget* parent, const QString& currentTheme,
                               const Theme& themeColors)
    : QDialog(parent), initialTheme_(currentTheme) {
    setWindowTitle(tr("Settings"));

    // The pages, in a stack the category tree switches between.
    stack_ = new QStackedWidget(this);
    QWidget* generalPage = buildGeneralPage();
    QWidget* themesPage = buildThemesPage(currentTheme, themeColors);
    QWidget* colorsPage = buildColorsPage(themeColors);
    QWidget* identPage = buildIdentPage();
    QWidget* mediaPage = buildMediaPage();
    QWidget* autoPage = buildAutoPage();
    QWidget* ignorePage = buildIgnorePage();
    QWidget* highlightPage = buildHighlightPage();
    QWidget* messagesPage = buildMessagesPage();
    QWidget* modulesPage = buildModulesPage();
    stack_->addWidget(generalPage);
    stack_->addWidget(themesPage);
    stack_->addWidget(colorsPage);
    stack_->addWidget(identPage);
    stack_->addWidget(mediaPage);
    stack_->addWidget(autoPage);
    stack_->addWidget(ignorePage);
    stack_->addWidget(highlightPage);
    stack_->addWidget(messagesPage);
    stack_->addWidget(modulesPage);

    // The category tree on the left, grouped the way mIRC groups these: the
    // ident daemon lives under Connect, the colours under Display.
    auto* tree = new QTreeWidget(this);
    tree->setHeaderHidden(true);
    tree->setColumnCount(1);
    tree->setFixedWidth(150);
    tree->setRootIsDecorated(true);

    auto* generalItem = new QTreeWidgetItem(tree, {tr("General")});
    generalItem->setData(0, Qt::UserRole, stack_->indexOf(generalPage));

    auto* connectNode = new QTreeWidgetItem(tree, {tr("Connect")});
    auto* identItem = new QTreeWidgetItem(connectNode, {tr("Identd")});
    identItem->setData(0, Qt::UserRole, stack_->indexOf(identPage));

    auto* displayNode = new QTreeWidgetItem(tree, {tr("Display")});
    auto* themesItem = new QTreeWidgetItem(displayNode, {tr("Themes")});
    themesItem->setData(0, Qt::UserRole, stack_->indexOf(themesPage));
    auto* colorsItem = new QTreeWidgetItem(displayNode, {tr("Colours")});
    colorsItem->setData(0, Qt::UserRole, stack_->indexOf(colorsPage));

    auto* mediaItem = new QTreeWidgetItem(tree, {tr("Sharing")});
    mediaItem->setData(0, Qt::UserRole, stack_->indexOf(mediaPage));

    // What happens to the people and words in a channel: what catches your
    // eye, who is given a mode, who is not heard at all.
    auto* ircNode = new QTreeWidgetItem(tree, {tr("IRC")});
    auto* messagesItem = new QTreeWidgetItem(ircNode, {tr("Messages")});
    messagesItem->setData(0, Qt::UserRole, stack_->indexOf(messagesPage));
    auto* highlightItem = new QTreeWidgetItem(ircNode, {tr("Highlight")});
    highlightItem->setData(0, Qt::UserRole, stack_->indexOf(highlightPage));
    auto* autoItem = new QTreeWidgetItem(ircNode, {tr("Auto op/voice")});
    autoItem->setData(0, Qt::UserRole, stack_->indexOf(autoPage));
    auto* ignoreItem = new QTreeWidgetItem(ircNode, {tr("Ignore")});
    ignoreItem->setData(0, Qt::UserRole, stack_->indexOf(ignorePage));

    auto* modulesItem = new QTreeWidgetItem(tree, {tr("Modules")});
    modulesItem->setData(0, Qt::UserRole, stack_->indexOf(modulesPage));

    tree->expandAll();
    connect(tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
                if (item == nullptr) {
                    return;
                }
                const QVariant page = item->data(0, Qt::UserRole);
                if (page.isValid()) {
                    stack_->setCurrentIndex(page.toInt());
                } else if (item->childCount() > 0) {
                    // A category header: show its first page rather than a blank.
                    item->setExpanded(true);
                    const QVariant first = item->child(0)->data(0, Qt::UserRole);
                    if (first.isValid()) {
                        stack_->setCurrentIndex(first.toInt());
                    }
                }
            });
    tree->setCurrentItem(themesItem);  // open on Themes

    auto* categoryLabel = new QLabel(tr("Category:"), this);
    auto* leftColumn = new QVBoxLayout;
    leftColumn->setContentsMargins(0, 0, 0, 0);
    leftColumn->addWidget(categoryLabel);
    leftColumn->addWidget(tree, 1);

    auto* body = new QHBoxLayout;
    body->addLayout(leftColumn);
    body->addWidget(stack_, 1);

    // OK / Cancel / Help, as mIRC has them. OK keeps a live theme change;
    // Cancel puts the theme back to what it was when the dialog opened.
    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &SettingsDialog::cancel);
    connect(buttons, &QDialogButtonBox::helpRequested, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://miracle.thern.io")));
    });
    // No button answers Enter. Every page saves as it is edited, so there is
    // nothing Enter needs to confirm — and the lists take a word or a mask
    // with Enter, which would otherwise close the dialog in the same stroke.
    for (QAbstractButton* button : buttons->buttons()) {
        if (auto* push = qobject_cast<QPushButton*>(button)) {
            push->setAutoDefault(false);
            push->setDefault(false);
        }
    }

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(body, 1);
    layout->addWidget(buttons);
    resize(560, 500);

    refresh();
}

void SettingsDialog::cancel() {
    // Undo a theme picked live in this session, then close.
    emit themeChosen(initialTheme_);
    reject();
}

QWidget* SettingsDialog::buildThemesPage(const QString& currentTheme,
                                         const Theme& themeColors) {
    auto* page = new QWidget(this);

    auto* group = new QGroupBox(tr("Theme"), page);
    auto* blurb = new QLabel(
        tr("The colours of the whole window. mIRC is black on white with the classic "
           "sixteen; NorthernIRC is dark navy with gold ops, green voice and per-nick "
           "colours; Dark and Light are this client's own."),
        group);
    blurb->setWordWrap(true);

    // Ordered pairs so the choice persisted as a short name maps back to a
    // button, and the label a person reads sits next to it.
    struct Choice {
        QString id;
        QString label;
    };
    static const Choice kChoices[] = {
        {QStringLiteral("dark"), tr("Dark")},
        {QStringLiteral("light"), tr("Light")},
        {QStringLiteral("mirc"), tr("mIRC")},
        {QStringLiteral("northern"), tr("NorthernIRC")},
        {QStringLiteral("transparent"), tr("Transparent")},
    };

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addSpacing(6);
    for (const Choice& choice : kChoices) {
        auto* button = new QRadioButton(choice.label, group);
        button->setChecked(choice.id == currentTheme);
        const QString id = choice.id;
        connect(button, &QRadioButton::toggled, this, [this, id](bool on) {
            if (on) {
                emit themeChosen(id);
            }
        });
        groupLayout->addWidget(button);
    }

    // Panel transparency lives here under Display, beside the theme. It makes
    // the server list, chat, edit box and member list translucent while the
    // menu, toolbar and status bar stay solid — and needs a compositor to show
    // the desktop through.
    auto* transGroup = new QGroupBox(tr("Transparency"), page);
    auto* transLayout = new QVBoxLayout(transGroup);
    auto* transBlurb = new QLabel(
        tr("Makes the panels translucent, each on its own. The edit box follows the "
           "chat window — they are one window — and the menu, toolbar and status bar "
           "always stay solid. Needs a compositor to show the desktop behind."),
        transGroup);
    transBlurb->setWordWrap(true);
    transLayout->addWidget(transBlurb);

    // Label beside slider rather than above it: three panels stacked two rows
    // deep each would push the page past the dialog, and a word-wrapped blurb
    // squashes rather than forcing the dialog taller, so the text would clip.
    auto* rowLayout = new QFormLayout;

    QSettings settings;
    opacity_ = PanelOpacity::load(settings);

    // One row per panel, built from a table so the three stay identical in
    // behaviour and only the label and the field they write differ.
    const struct {
        QString label;
        int PanelOpacity::*field;
    } rows[] = {
        {tr("Server list"), &PanelOpacity::serverList},
        {tr("Chat window"), &PanelOpacity::chat},
        {tr("Member list"), &PanelOpacity::nickList},
    };
    for (const auto& row : rows) {
        const int percent = opacity_.*row.field;
        auto* value = new QLabel(tr("%1: %2%").arg(row.label).arg(percent), transGroup);
        value->setMinimumWidth(value->fontMetrics().horizontalAdvance(tr("%1: 100%").arg(row.label)));
        auto* slider = new QSlider(Qt::Horizontal, transGroup);
        slider->setRange(30, 100);  // never fully invisible
        slider->setValue(percent);
        slider->setSingleStep(5);
        slider->setPageStep(10);
        const QString label = row.label;
        int PanelOpacity::*field = row.field;
        connect(slider, &QSlider::valueChanged, this, [this, value, label, field](int chosen) {
            value->setText(tr("%1: %2%").arg(label).arg(chosen));
            opacity_.*field = chosen;
            QSettings store;
            opacity_.save(store);
            emit opacityChanged(opacity_);
        });
        rowLayout->addRow(value, slider);
    }
    transLayout->addLayout(rowLayout);

    // Whatever is installed, by name, plus a size. Kept apart from the theme
    // so that switching theme does not take the choice back, and resettable
    // because a font picked blind can leave the client hard to read.
    auto* fontGroup = new QGroupBox(tr("Font"), page);
    auto* fontLayout = new QFormLayout(fontGroup);

    QSettings fontSettings;
    const QString savedFamily =
        fontSettings.value(QStringLiteral("font/family")).toString();
    const int savedSize = fontSettings.value(QStringLiteral("font/size"), 0).toInt();

    auto* familyBox = new QFontComboBox(fontGroup);
    familyBox->setFontFilters(QFontComboBox::AllFonts);
    familyBox->setCurrentFont(
        QFont(savedFamily.isEmpty() ? themeColors.font.family() : savedFamily));
    familyBox->setToolTip(tr("Every font installed on this system. A fixed-width one "
                             "keeps columns and ASCII art lined up."));

    auto* sizeBox = new QSpinBox(fontGroup);
    sizeBox->setRange(6, 36);
    sizeBox->setSuffix(tr(" pt"));
    sizeBox->setValue(savedSize > 0 ? savedSize : themeColors.font.pointSize());

    auto* resetFont = new QPushButton(tr("Use the theme's font"), fontGroup);

    connect(familyBox, &QFontComboBox::currentFontChanged, this, [this](const QFont& chosen) {
        QSettings().setValue(QStringLiteral("font/family"), chosen.family());
        emit fontChanged();
    });
    connect(sizeBox, &QSpinBox::valueChanged, this, [this](int points) {
        QSettings().setValue(QStringLiteral("font/size"), points);
        emit fontChanged();
    });
    connect(resetFont, &QPushButton::clicked, this,
            [this, familyBox, sizeBox, themeColors]() {
                QSettings store;
                store.remove(QStringLiteral("font/family"));
                store.remove(QStringLiteral("font/size"));
                const QSignalBlocker blockFamily(familyBox);
                const QSignalBlocker blockSize(sizeBox);
                familyBox->setCurrentFont(QFont(themeColors.font.family()));
                sizeBox->setValue(themeColors.font.pointSize());
                emit fontChanged();
            });

    fontLayout->addRow(tr("Family"), familyBox);
    fontLayout->addRow(tr("Size"), sizeBox);
    fontLayout->addRow(QString(), resetFont);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    layout->addWidget(fontGroup);
    layout->addWidget(transGroup);
    layout->addStretch();

    // Scrolled, like the colours page: the blurbs here are word-wrapped, and
    // a word-wrapped label would rather be squashed than force the dialog
    // taller — so without this the text silently clips as the page grows.
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    return scroll;
}

QWidget* SettingsDialog::buildColorsPage(const Theme& theme) {
    // mIRC lets you override its palette while a theme is chosen; this is the
    // same idea — every role of the current theme, each with a swatch that
    // opens a colour picker. The change is saved against the theme's name, so
    // switching themes and coming back keeps the tweaks.
    auto* page = new QWidget(this);
    auto* outer = new QVBoxLayout(page);

    auto* blurb = new QLabel(
        tr("Fine-tune any colour of the chosen theme. Each theme keeps its own "
           "changes; Reset puts the current theme back to how it ships."),
        page);
    blurb->setWordWrap(true);
    outer->addWidget(blurb);

    // The list can be taller than the dialog, so it scrolls.
    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* grid = new QWidget(scroll);
    auto* gridLayout = new QGridLayout(grid);
    gridLayout->setColumnStretch(0, 1);

    int row = 0;
    for (const Theme::ColorRole& role : Theme::colorRoles()) {
        const QString id = QString::fromLatin1(role.id);
        auto* label = new QLabel(QString::fromUtf8(role.label), grid);
        auto* swatch = new QPushButton(grid);
        swatch->setFixedSize(64, 22);
        swatch->setCursor(Qt::PointingHandCursor);
        swatch->setToolTip(tr("Click to change"));
        swatches_.insert(id, swatch);
        connect(swatch, &QPushButton::clicked, this, [this, id, swatch]() {
            const QColor current = swatch->property("swatchColor").value<QColor>();
            const QColor picked = QColorDialog::getColor(current, this, tr("Choose colour"));
            if (picked.isValid()) {
                emit colorChosen(id, picked);
            }
        });
        gridLayout->addWidget(label, row, 0);
        gridLayout->addWidget(swatch, row, 1);
        ++row;
    }
    scroll->setWidget(grid);
    outer->addWidget(scroll, 1);

    auto* reset = new QPushButton(tr("Reset to theme defaults"), page);
    connect(reset, &QPushButton::clicked, this, [this]() { emit colorsReset(); });
    outer->addWidget(reset, 0, Qt::AlignLeft);

    showThemeColors(theme);
    return page;
}

void SettingsDialog::showThemeColors(const Theme& theme) {
    for (const Theme::ColorRole& role : Theme::colorRoles()) {
        QPushButton* swatch = swatches_.value(QString::fromLatin1(role.id), nullptr);
        if (swatch == nullptr) {
            continue;
        }
        const QColor colour = theme.*(role.member);
        swatch->setProperty("swatchColor", colour);
        swatch->setStyleSheet(
            QStringLiteral("QPushButton { background-color: %1; border: 1px solid #888888; }")
                .arg(colour.name()));
    }
}

QWidget* SettingsDialog::buildGeneralPage() {
    auto* page = new QWidget(this);
    QSettings settings;

    // Each box writes its setting the moment it is toggled; the window reads
    // these live, so there is nothing to apply on OK.
    const auto boolBox = [&](const QString& label, const QString& key, bool fallback,
                             const QString& tip) {
        auto* box = new QCheckBox(label, page);
        box->setChecked(settings.value(key, fallback).toBool());
        box->setToolTip(tip);
        connect(box, &QCheckBox::toggled, this, [key](bool on) {
            QSettings().setValue(key, on);
        });
        return box;
    };

    // One switch for all of it — the same as View → Notifications — and one
    // for each way of being told, hanging off it as the log kinds do below.
    auto* notifyGroup = new QGroupBox(tr("Notifications"), page);
    auto* notifyLayout = new QVBoxLayout(notifyGroup);
    auto* notifyMaster = boolBox(tr("Tell me about a mention or a private message"),
                                 QStringLiteral("notify/enabled"), true,
                                 tr("Off silences both of the below. Also under View → "
                                    "Notifications."));
    notifyLayout->addWidget(notifyMaster);
    auto* notifyWays = new QWidget(notifyGroup);
    auto* notifyWaysLayout = new QVBoxLayout(notifyWays);
    notifyWaysLayout->setContentsMargins(18, 0, 0, 0);
    notifyWaysLayout->addWidget(boolBox(tr("With a desktop notification"),
                                        QStringLiteral("notify/desktop"), true,
                                        tr("Needs a system tray to show the notification.")));
    notifyWaysLayout->addWidget(boolBox(tr("With a sound"), QStringLiteral("notify/beep"), true,
                                        tr("Play the system alert sound.")));
    notifyWays->setEnabled(notifyMaster->isChecked());
    connect(notifyMaster, &QCheckBox::toggled, notifyWays, &QWidget::setEnabled);
    notifyLayout->addWidget(notifyWays);

    auto* logGroup = new QGroupBox(tr("Logging"), page);
    auto* logLayout = new QVBoxLayout(logGroup);
    auto* logMaster = boolBox(tr("Log conversations to disk"),
                              QStringLiteral("logging/enabled"), false,
                              tr("Writes plain-text logs under a logs/ folder beside the "
                                 "configuration, one file per window, as the lines arrive."));
    logLayout->addWidget(logMaster);

    // What to keep, one switch each: a channel log is a record of a room, a
    // query log a conversation, a status log mostly diagnostics. Indented and
    // disabled together, so it is clear they hang off the switch above.
    auto* kinds = new QWidget(logGroup);
    auto* kindsLayout = new QVBoxLayout(kinds);
    kindsLayout->setContentsMargins(18, 0, 0, 0);
    for (const auto& kind : {
             std::make_tuple(tr("Channels"), QStringLiteral("logging/channels"),
                             tr("Everything said in a channel you are in.")),
             std::make_tuple(tr("Private queries"), QStringLiteral("logging/queries"),
                             tr("One-to-one conversations.")),
             std::make_tuple(tr("Server / status windows"), QStringLiteral("logging/status"),
                             tr("Numerics, notices and the client's own diagnostics.")),
         }) {
        kindsLayout->addWidget(
            boolBox(std::get<0>(kind), std::get<1>(kind), true, std::get<2>(kind)));
    }
    kinds->setEnabled(logMaster->isChecked());
    connect(logMaster, &QCheckBox::toggled, kinds, &QWidget::setEnabled);
    logLayout->addWidget(kinds);

    // Where they land, and a way straight to them: a log nobody can find is
    // one nobody reads.
    const QDir logDir(QFileInfo(QSettings().fileName()).absolutePath());
    const QString logPath = logDir.filePath(QStringLiteral("logs"));
    auto* logWhere = new QLabel(tr("Folder: %1").arg(logPath), logGroup);
    logWhere->setWordWrap(true);
    logWhere->setEnabled(false);
    auto* openLogs = new QPushButton(tr("Open the log folder"), logGroup);
    connect(openLogs, &QPushButton::clicked, this, [logPath]() {
        QDir().mkpath(logPath);
        QDesktopServices::openUrl(QUrl::fromLocalFile(logPath));
    });
    logLayout->addWidget(logWhere);
    logLayout->addWidget(openLogs);

    // Starting with the session is a file, not a setting: the desktop
    // environment reads ~/.config/autostart, and nothing the client stores
    // would be seen by it. The box reflects whether that file is there.
    auto* startGroup = new QGroupBox(tr("Startup"), page);
    auto* startLayout = new QVBoxLayout(startGroup);
    auto* startBox = new QCheckBox(tr("Start MiracleIRC when I log in"), startGroup);
    startBox->setChecked(autostartEnabled());
    startBox->setToolTip(tr("Writes a desktop entry to ~/.config/autostart. It points at "
                            "the client you are running now."));
    auto* startNote = new QLabel(startGroup);
    startNote->setWordWrap(true);
    startNote->setEnabled(false);
    const auto describeAutostart = [startNote]() {
        startNote->setText(autostartEnabled()
                               ? tr("Autostart file: %1").arg(autostartFilePath())
                               : tr("Not set to start with the session."));
    };
    describeAutostart();
    connect(startBox, &QCheckBox::toggled, this, [this, describeAutostart, startBox](bool on) {
        const QString problem = setAutostartEnabled(on);
        if (!problem.isEmpty()) {
            QMessageBox::warning(this, tr("Startup"), problem);
            const QSignalBlocker blocker(startBox);
            startBox->setChecked(autostartEnabled());
        }
        describeAutostart();
    });
    startLayout->addWidget(startBox);
    startLayout->addWidget(startNote);

    auto* eventsGroup = new QGroupBox(tr("Events"), page);
    auto* eventsLayout = new QVBoxLayout(eventsGroup);
    eventsLayout->addWidget(boolBox(
        tr("Show user@host when someone joins"), QStringLiteral("display/joinHosts"), true,
        tr("\"fred (fred@example.net) has joined\" rather than \"fred has joined\" — "
           "the host is what an auto-op or ignore rule is made from.")));

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(notifyGroup);
    layout->addWidget(eventsGroup);
    layout->addWidget(logGroup);
    layout->addWidget(startGroup);
    layout->addStretch();
    return page;
}

QWidget* SettingsDialog::buildAutoPage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Give op or voice on join"), page);

    auto* blurb = new QLabel(
        tr("When someone joins a channel you hold op in, and their "
           "<tt>nick!user@host</tt> matches a rule here, they are given the mode. "
           "Match on the host rather than the nick where you can — anyone can take a "
           "nick, and few can take a host. <tt>*</tt> and <tt>?</tt> work in both the "
           "mask and the channel; a channel of <tt>*</tt> means everywhere."),
        group);
    blurb->setWordWrap(true);
    blurb->setTextFormat(Qt::RichText);

    autoTree_ = new QTreeWidget(group);
    autoTree_->setColumnCount(3);
    autoTree_->setHeaderLabels({tr("Mode"), tr("Mask"), tr("Channel")});
    autoTree_->setRootIsDecorated(false);
    autoTree_->setSelectionMode(QAbstractItemView::SingleSelection);
    autoTree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    showAutoRules();

    auto* mode = new QComboBox(group);
    mode->addItem(tr("Op"), QChar(QLatin1Char('o')));
    mode->addItem(tr("Voice"), QChar(QLatin1Char('v')));
    auto* mask = new QLineEdit(group);
    mask->setPlaceholderText(tr("*!*@some.host, or a nick"));
    auto* channel = new QLineEdit(group);
    channel->setPlaceholderText(QStringLiteral("*"));

    auto* add = new QPushButton(tr("&Add"), group);
    auto* remove = new QPushButton(tr("&Remove"), group);

    connect(add, &QPushButton::clicked, this, [this, mode, mask, channel]() {
        if (mask->text().trimmed().isEmpty()) {
            return;
        }
        AutoRule rule;
        rule.mode = mode->currentData().toChar().toLatin1();
        rule.mask = normalizedMask(mask->text());
        const QString where = channel->text().trimmed();
        rule.channel = where.isEmpty() ? QStringLiteral("*") : where;

        QList<AutoRule> rules = AutoRule::load();
        if (!rules.contains(rule)) {
            rules.append(rule);
            AutoRule::save(rules);
            emit autoRulesChanged();
        }
        mask->clear();
        channel->clear();
        showAutoRules();
    });
    connect(mask, &QLineEdit::returnPressed, add, &QPushButton::click);
    connect(channel, &QLineEdit::returnPressed, add, &QPushButton::click);
    connect(remove, &QPushButton::clicked, this, [this]() {
        QTreeWidgetItem* item = autoTree_->currentItem();
        if (item == nullptr) {
            return;
        }
        QList<AutoRule> rules = AutoRule::load();
        rules.removeAll(AutoRule::decode(item->data(0, Qt::UserRole).toString()));
        AutoRule::save(rules);
        emit autoRulesChanged();
        showAutoRules();
    });

    auto* form = new QFormLayout;
    form->addRow(tr("Give"), mode);
    form->addRow(tr("To"), mask);
    form->addRow(tr("On channel"), channel);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addWidget(autoTree_, 1);
    groupLayout->addLayout(form);
    groupLayout->addLayout(buttons);

    // Op on request, for IRC operators. Whether the asker really is one is
    // the server's to say, in a WHOIS, not anything they can type.
    QSettings settings;
    auto* operitGroup = new QGroupBox(tr("Op an IRC operator who asks"), page);
    auto* operitBlurb = new QLabel(
        tr("When someone says the word below in one of these channels, and you hold "
           "op there, a WHOIS asks the server whether they are an IRC operator; if "
           "they are, they are given op. Channels are separated by spaces or commas; "
           "<tt>*</tt> and <tt>?</tt> work."),
        operitGroup);
    operitBlurb->setWordWrap(true);
    operitBlurb->setTextFormat(Qt::RichText);

    auto* operitOn = new QCheckBox(tr("Op an IRC operator who asks for it"), operitGroup);
    operitOn->setChecked(settings.value(QStringLiteral("operit/enabled"), false).toBool());
    auto* operitWord = new QLineEdit(
        settings.value(QStringLiteral("operit/word"), QStringLiteral("operit")).toString(),
        operitGroup);
    operitWord->setPlaceholderText(QStringLiteral("operit"));
    auto* operitChannels = new QLineEdit(
        settings.value(QStringLiteral("operit/channels")).toString(), operitGroup);
    operitChannels->setPlaceholderText(tr("#channel #other"));

    const auto showOperitState = [operitOn, operitWord, operitChannels]() {
        operitWord->setEnabled(operitOn->isChecked());
        operitChannels->setEnabled(operitOn->isChecked());
    };
    showOperitState();
    connect(operitOn, &QCheckBox::toggled, this, [showOperitState](bool on) {
        QSettings().setValue(QStringLiteral("operit/enabled"), on);
        showOperitState();
    });
    connect(operitWord, &QLineEdit::textChanged, this, [](const QString& text) {
        QSettings().setValue(QStringLiteral("operit/word"), text.trimmed());
    });
    connect(operitChannels, &QLineEdit::textChanged, this, [](const QString& text) {
        QSettings().setValue(QStringLiteral("operit/channels"), text.trimmed());
    });

    auto* operitForm = new QFormLayout;
    operitForm->addRow(tr("Word"), operitWord);
    operitForm->addRow(tr("In channels"), operitChannels);

    auto* operitLayout = new QVBoxLayout(operitGroup);
    operitLayout->addWidget(operitBlurb);
    operitLayout->addWidget(operitOn);
    operitLayout->addLayout(operitForm);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group, 1);
    layout->addWidget(operitGroup);
    return page;
}

void SettingsDialog::showAutoRules() {
    autoTree_->clear();
    for (const AutoRule& rule : AutoRule::load()) {
        auto* item = new QTreeWidgetItem(
            autoTree_, {rule.mode == 'o' ? tr("Op") : tr("Voice"), rule.mask, rule.channel});
        item->setData(0, Qt::UserRole, rule.encoded());
    }
    autoTree_->resizeColumnToContents(0);
}

QWidget* SettingsDialog::buildIgnorePage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Ignore"), page);

    auto* blurb = new QLabel(
        tr("Messages, notices and CTCPs from anyone whose <tt>nick!user@host</tt> "
           "matches a mask here never reach a window. A bare nick becomes "
           "<tt>nick!*@*</tt>; <tt>*!*@some.host</tt> keeps someone out whatever nick "
           "they take. The same list <tt>/ignore</tt> and <tt>/unignore</tt> edit, and "
           "Ignore on a nick's right-click menu adds to."),
        group);
    blurb->setWordWrap(true);
    blurb->setTextFormat(Qt::RichText);

    ignoreTree_ = new QTreeWidget(group);
    ignoreTree_->setColumnCount(1);
    ignoreTree_->setHeaderLabels({tr("Mask")});
    ignoreTree_->setRootIsDecorated(false);
    ignoreTree_->setSelectionMode(QAbstractItemView::SingleSelection);
    showIgnoreMasks();

    auto* mask = new QLineEdit(group);
    mask->setPlaceholderText(tr("*!*@some.host, or a nick"));
    auto* add = new QPushButton(tr("&Add"), group);
    auto* remove = new QPushButton(tr("&Remove"), group);

    const auto store = [](const QStringList& masks) {
        QSettings().setValue(QStringLiteral("ignore/masks"), masks);
    };
    const auto addMask = [this, mask, store]() {
        if (mask->text().trimmed().isEmpty()) {
            return;
        }
        const QString normal = normalizedMask(mask->text());
        QStringList masks = QSettings().value(QStringLiteral("ignore/masks")).toStringList();
        if (!masks.contains(normal)) {
            masks.append(normal);
            store(masks);
            emit ignoreListChanged();
        }
        mask->clear();
        showIgnoreMasks();
    };
    connect(add, &QPushButton::clicked, this, addMask);
    connect(mask, &QLineEdit::returnPressed, this, addMask);
    connect(remove, &QPushButton::clicked, this, [this, store]() {
        QTreeWidgetItem* item = ignoreTree_->currentItem();
        if (item == nullptr) {
            return;
        }
        QStringList masks = QSettings().value(QStringLiteral("ignore/masks")).toStringList();
        masks.removeAll(item->text(0));
        store(masks);
        emit ignoreListChanged();
        showIgnoreMasks();
    });

    auto* form = new QFormLayout;
    form->addRow(tr("Ignore"), mask);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addWidget(ignoreTree_, 1);
    groupLayout->addLayout(form);
    groupLayout->addLayout(buttons);

    // Flood protection: someone who sends too much too fast lands on a
    // temporary ignore for a while. Written as it is changed, like the list.
    auto* floodGroup = new QGroupBox(tr("Flood protection"), page);
    floodGroup->setCheckable(true);
    QSettings settings;
    floodGroup->setChecked(settings.value(QStringLiteral("flood/enabled"), true).toBool());
    connect(floodGroup, &QGroupBox::toggled, this, [](bool on) {
        QSettings().setValue(QStringLiteral("flood/enabled"), on);
    });

    const auto spin = [floodGroup](const QString& key, int fallback, int low, int high,
                                   const QString& suffix) {
        auto* box = new QSpinBox(floodGroup);
        box->setRange(low, high);
        box->setSuffix(suffix);
        box->setValue(QSettings().value(key, fallback).toInt());
        QObject::connect(box, &QSpinBox::valueChanged, box,
                         [key](int value) { QSettings().setValue(key, value); });
        return box;
    };
    auto* floodLines = spin(QStringLiteral("flood/lines"), 8, 2, 100, tr(" lines"));
    auto* floodSeconds = spin(QStringLiteral("flood/seconds"), 4, 1, 60, tr(" s"));
    auto* floodMinutes = spin(QStringLiteral("flood/minutes"), 60, 1, 24 * 60, tr(" min"));

    auto* floodBlurb = new QLabel(
        tr("Anyone who sends more than this many messages, notices or CTCPs within "
           "the time below is ignored by host (<tt>*!*@host</tt>) for a while, and "
           "the window says so. <tt>/ignore</tt> lists them, <tt>/unignore</tt> "
           "lifts one early; a restart forgives everyone."),
        floodGroup);
    floodBlurb->setWordWrap(true);
    floodBlurb->setTextFormat(Qt::RichText);

    auto* floodForm = new QFormLayout;
    floodForm->addRow(tr("More than"), floodLines);
    floodForm->addRow(tr("Within"), floodSeconds);
    floodForm->addRow(tr("Ignore for"), floodMinutes);

    auto* floodLayout = new QVBoxLayout(floodGroup);
    floodLayout->addWidget(floodBlurb);
    floodLayout->addLayout(floodForm);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group, 1);
    layout->addWidget(floodGroup);
    return page;
}

void SettingsDialog::showIgnoreMasks() {
    ignoreTree_->clear();
    for (const QString& mask :
         QSettings().value(QStringLiteral("ignore/masks")).toStringList()) {
        new QTreeWidgetItem(ignoreTree_, {mask});
    }
}

QWidget* SettingsDialog::buildMessagesPage() {
    auto* page = new QWidget(this);
    QSettings settings;

    const auto boolBox = [&](QWidget* parent, const QString& label, const QString& key,
                             bool fallback, const QString& tip) {
        auto* box = new QCheckBox(label, parent);
        box->setChecked(settings.value(key, fallback).toBool());
        box->setToolTip(tip);
        connect(box, &QCheckBox::toggled, this, [key](bool on) {
            QSettings().setValue(key, on);
        });
        return box;
    };

    auto* whereGroup = new QGroupBox(tr("Where they land"), page);
    auto* whereLayout = new QVBoxLayout(whereGroup);
    whereLayout->addWidget(boolBox(
        whereGroup, tr("Show CTCP requests and replies in the window in front"),
        QStringLiteral("routing/ctcpInFront"), true,
        tr("Who asked for your VERSION, and what theirs is, where you are looking. Off "
           "puts them in the channel they came to, or the status window.")));
    whereLayout->addWidget(boolBox(
        whereGroup, tr("Show private notices in the window in front"),
        QStringLiteral("routing/noticesInFront"), true,
        tr("A /notice to you from someone, and one you send to a nick with no window "
           "open. Off puts them in the status window. The server's own notices stay "
           "there either way.")));
    whereLayout->addWidget(boolBox(
        whereGroup, tr("Bring a new private message to the front"),
        QStringLiteral("routing/raiseQueries"), false,
        tr("Off opens it behind the window you are in, and the server list shows it "
           "with the number of lines waiting.")));

    auto* binaryGroup = new QGroupBox(tr("Binary"), page);
    auto* binaryLayout = new QVBoxLayout(binaryGroup);
    binaryLayout->addWidget(boolBox(
        binaryGroup, tr("Translate messages written in ones and zeros"),
        QStringLiteral("binary/translate"), true,
        tr("\"01101000 01101001\" is shown with \"(hi)\" after it. /binary <text> "
           "sends your own that way.")));

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(whereGroup);
    layout->addWidget(binaryGroup);
    layout->addStretch();
    return page;
}

QWidget* SettingsDialog::buildHighlightPage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Highlight"), page);

    auto* blurb = new QLabel(
        tr("A line that says your nick, or one of the words below, is marked in the "
           "scrollback, turns its channel orange in the server list, and raises a "
           "notification. Matched as whole words, whatever the case."),
        group);
    blurb->setWordWrap(true);

    QSettings settings;
    auto* ownNick = new QCheckBox(tr("Highlight my own nickname"), group);
    ownNick->setChecked(settings.value(QStringLiteral("highlight/ownNick"), true).toBool());
    connect(ownNick, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("highlight/ownNick"), on);
        emit highlightsChanged();
    });

    wordsTree_ = new QTreeWidget(group);
    wordsTree_->setColumnCount(1);
    wordsTree_->setHeaderLabels({tr("Also highlight")});
    wordsTree_->setRootIsDecorated(false);
    wordsTree_->setSelectionMode(QAbstractItemView::SingleSelection);
    showHighlightWords();

    auto* word = new QLineEdit(group);
    word->setPlaceholderText(tr("a word, a name, a nick you also go by"));
    auto* add = new QPushButton(tr("&Add"), group);
    auto* remove = new QPushButton(tr("&Remove"), group);

    const auto addWord = [this, word]() {
        const QString text = word->text().trimmed();
        if (text.isEmpty()) {
            return;
        }
        QStringList words = QSettings().value(QStringLiteral("highlight/words")).toStringList();
        if (!words.contains(text, Qt::CaseInsensitive)) {
            words.append(text);
            QSettings().setValue(QStringLiteral("highlight/words"), words);
            emit highlightsChanged();
        }
        word->clear();
        showHighlightWords();
    };
    connect(add, &QPushButton::clicked, this, addWord);
    connect(word, &QLineEdit::returnPressed, this, addWord);
    connect(remove, &QPushButton::clicked, this, [this]() {
        QTreeWidgetItem* item = wordsTree_->currentItem();
        if (item == nullptr) {
            return;
        }
        QStringList words = QSettings().value(QStringLiteral("highlight/words")).toStringList();
        words.removeAll(item->text(0));
        QSettings().setValue(QStringLiteral("highlight/words"), words);
        emit highlightsChanged();
        showHighlightWords();
    });

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addWidget(ownNick);
    groupLayout->addWidget(wordsTree_, 1);
    groupLayout->addWidget(word);
    groupLayout->addLayout(buttons);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    return page;
}

void SettingsDialog::showHighlightWords() {
    wordsTree_->clear();
    for (const QString& word :
         QSettings().value(QStringLiteral("highlight/words")).toStringList()) {
        new QTreeWidgetItem(wordsTree_, {word});
    }
}

QWidget* SettingsDialog::buildMediaPage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Media host"), page);

    auto* blurb = new QLabel(
        tr("Where the share button puts screenshots and files. It posts the file and "
           "gets a link back, which goes into the edit box for you to send. Anything "
           "that takes a multipart POST and answers with a URL will do; the default is "
           "media.thern.io, whose token you can read with "
           "<tt>ssh cdn 'cat /srv/media-app/token'</tt>."),
        group);
    blurb->setWordWrap(true);
    blurb->setTextFormat(Qt::RichText);

    QSettings settings;
    auto* url = new QLineEdit(
        settings.value(QStringLiteral("media/url"),
                       QStringLiteral("https://media.thern.io/upload"))
            .toString(),
        group);
    auto* token = new QLineEdit(settings.value(QStringLiteral("media/token")).toString(), group);
    token->setEchoMode(QLineEdit::Password);
    token->setPlaceholderText(tr("sent as Authorization: Bearer ..."));
    auto* field = new QLineEdit(
        settings.value(QStringLiteral("media/field"), QStringLiteral("file")).toString(), group);
    field->setToolTip(tr("The multipart field the file is sent under. media.thern.io "
                         "takes the first file whatever it is called."));

    // Written as they are typed, like every other page here: there is nothing
    // to apply on OK, and a half-typed token simply does not work yet.
    connect(url, &QLineEdit::textChanged, this, [](const QString& text) {
        QSettings().setValue(QStringLiteral("media/url"), text.trimmed());
    });
    connect(token, &QLineEdit::textChanged, this, [](const QString& text) {
        QSettings().setValue(QStringLiteral("media/token"), text.trimmed());
    });
    connect(field, &QLineEdit::textChanged, this, [](const QString& text) {
        QSettings().setValue(QStringLiteral("media/field"), text.trimmed());
    });

    auto* form = new QFormLayout;
    form->addRow(tr("Upload to"), url);
    form->addRow(tr("Token"), token);
    form->addRow(tr("Field name"), field);

    auto* atOnce = new QCheckBox(tr("Send the link straight away"), group);
    atOnce->setChecked(settings.value(QStringLiteral("media/sendAtOnce"), false).toBool());
    atOnce->setToolTip(tr("Off: the link lands in the edit box so you can type around it."));
    connect(atOnce, &QCheckBox::toggled, this, [](bool on) {
        QSettings().setValue(QStringLiteral("media/sendAtOnce"), on);
    });

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addLayout(form);
    groupLayout->addWidget(atOnce);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    layout->addStretch();
    return page;
}

QWidget* SettingsDialog::buildModulesPage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Modules"), page);
    auto* blurb = new QLabel(
        tr("Optional parts of the client. Each is off until you switch it on, and can be "
           "switched on or off at any time, also with /module."),
        group);
    blurb->setWordWrap(true);

    auto* fishBox = new QCheckBox(tr("FiSH — Blowfish-encrypted channels and queries"), group);
    fishBox->setToolTip(tr("Talk encrypted with FiSH-irssi, fish10, HexChat and WeeChat's "
                           "fish.py. Then use /setkey and /keyx."));
#ifdef MIRACLE_HAVE_FISH
    fishBox->setChecked(QSettings().value(QStringLiteral("modules/fish"), false).toBool());
    connect(fishBox, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("modules/fish"), on);
        emit modulesChanged();
    });
#else
    fishBox->setEnabled(false);
    fishBox->setText(fishBox->text() + tr(" (not built into this copy)"));
#endif

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addWidget(fishBox);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    layout->addStretch();
    return page;
}

QWidget* SettingsDialog::buildIdentPage() {
    auto* page = new QWidget(this);
    auto* group = new QGroupBox(tr("Ident (RFC 1413)"), page);

    auto* blurb = new QLabel(
        tr("Most IRC networks ask port 113 who is connecting, and prefix your user name "
           "with ~ when nothing answers. The answer comes from a system daemon rather "
           "than from MiracleIRC, because port 113 is privileged and a chat client "
           "should not be."),
        group);
    blurb->setWordWrap(true);

    summary_ = new QLabel(group);
    summary_->setTextFormat(Qt::RichText);
    detail_ = new QLabel(group);
    detail_->setEnabled(false);
    detail_->setWordWrap(true);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    progress_ = new QLabel(group);
    progress_->setWordWrap(true);
    progress_->hide();

    enable_ = new QPushButton(group);
    install_ = new QPushButton(tr("Install oidentd..."), group);
    refresh_ = new QPushButton(tr("Re-check"), group);

    connect(refresh_, &QPushButton::clicked, this, &SettingsDialog::refresh);
    connect(enable_, &QPushButton::clicked, this, [this]() {
        const bool turningOn = !status_.unitActive;
        const QStringList command = turningOn ? identdEnableCommand(status_)
                                              : identdDisableCommand(status_);
        runPrivileged(command, turningOn ? tr("Enabling %1...").arg(status_.unit)
                                         : tr("Disabling %1...").arg(status_.unit));
    });
    connect(install_, &QPushButton::clicked, this,
            [this]() { runPrivileged(identdInstallCommand(), tr("Installing oidentd...")); });

    auto* buttonRow = new QHBoxLayout;
    buttonRow->addWidget(enable_);
    buttonRow->addWidget(install_);
    buttonRow->addWidget(refresh_);
    buttonRow->addStretch();

    auto* groupLayout = new QVBoxLayout(group);
    groupLayout->addWidget(blurb);
    groupLayout->addSpacing(6);
    groupLayout->addWidget(summary_);
    groupLayout->addWidget(detail_);
    groupLayout->addWidget(progress_);
    groupLayout->addSpacing(4);
    groupLayout->addLayout(buttonRow);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(group);
    layout->addStretch();
    return page;
}

void SettingsDialog::refresh() {
    status_ = probeIdentd();

    if (status_.answering()) {
        summary_->setText(tr("<b>Answering.</b> Something is listening on port 113, so "
                             "servers will see <b>%1</b> rather than ~%1.")
                              .arg(status_.identUser));
    } else if (status_.installed) {
        summary_->setText(tr("<b>Installed but not answering.</b> Servers will see "
                             "<b>~%1</b>.")
                              .arg(status_.identUser));
    } else {
        summary_->setText(tr("<b>No ident daemon installed.</b> Servers will see "
                             "<b>~%1</b>.")
                              .arg(status_.identUser));
    }

    QStringList facts;
    if (status_.installed) {
        facts.append(status_.version.isEmpty() ? status_.program
                                               : tr("%1 — %2").arg(status_.program,
                                                                   status_.version));
        if (status_.unitKnown) {
            facts.append(tr("%1: %2, %3")
                             .arg(status_.unit,
                                  status_.unitEnabled ? tr("enabled at boot")
                                                      : tr("not enabled at boot"),
                                  status_.unitActive ? tr("running") : tr("stopped")));
        } else {
            facts.append(tr("no systemd unit found — started some other way, or not at all"));
        }
    }
    detail_->setText(facts.join(QStringLiteral("\n")));
    detail_->setVisible(!facts.isEmpty());

    const bool busy = running_ != nullptr;
    install_->setVisible(!status_.installed);
    install_->setEnabled(!busy && !identdInstallCommand().isEmpty());
    enable_->setVisible(status_.installed && status_.unitKnown);
    enable_->setEnabled(!busy);
    enable_->setText(status_.unitActive ? tr("Turn off") : tr("Turn on"));
    refresh_->setEnabled(!busy);
}

void SettingsDialog::runPrivileged(const QStringList& command, const QString& runningText) {
    if (running_ != nullptr || command.isEmpty()) {
        return;
    }

    // Shown in full: the user is about to be asked for a root password by a
    // chat client, and is entitled to know exactly what it will run.
    progress_->setText(tr("%1\n$ %2").arg(runningText, command.join(QLatin1Char(' '))));
    progress_->show();

    // The process is captured rather than read back off the member, because
    // errorOccurred and finished both fire for a command that never started
    // and whichever runs second must find the work already done.
    auto* process = new QProcess(this);
    running_ = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus) {
        if (running_ != process) {
            return;
        }
        const QString output = QString::fromLocal8Bit(process->readAll()).trimmed();
        process->deleteLater();
        running_ = nullptr;

        if (code == 0) {
            progress_->setText(tr("Done."));
        } else if (code == 126 || code == 127) {
            // pkexec's own codes for "dismissed" and "not authorised".
            progress_->setText(tr("Cancelled — nothing was changed."));
        } else {
            progress_->setText(tr("Failed (exit %1).%2")
                                   .arg(code)
                                   .arg(output.isEmpty() ? QString()
                                                         : QStringLiteral("\n") + output));
        }
        refresh();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError) {
        if (running_ != process) {
            return;
        }
        progress_->setText(tr("Could not run pkexec. Run the command above yourself."));
        process->deleteLater();
        running_ = nullptr;
        refresh();
    });

    process->start(command.first(), command.mid(1));
    refresh();
}

}  // namespace miracle::gui
