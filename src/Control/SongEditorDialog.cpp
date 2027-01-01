// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SongEditorDialog.h"
#include "AppStyle.h"
#include "Core/SettingsManager.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QSplitter>
#include <QLabel>
#include <QMessageBox>
#include <QRegularExpression>
#include <QDebug>
#include <QShortcut>
#include <QTextBlock>
#include <QTextCursor>

namespace Clarity {

SongEditorDialog::SongEditorDialog(QWidget* parent)
    : QDialog(parent)
    , m_standardLines(SettingsManager().songFormat().maxLines)
    , m_currentSectionIndex(-1)
{
    setupUI();
    setWindowTitle(tr("Song Editor"));
    resize(700, 600);
}

void SongEditorDialog::setupUI()
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);

    // Metadata section
    QGroupBox* metadataGroup = new QGroupBox(tr("Song Information"), this);
    QFormLayout* metadataLayout = new QFormLayout(metadataGroup);

    m_titleEdit = new QLineEdit(this);
    m_titleEdit->setPlaceholderText("Enter song title...");
    metadataLayout->addRow("Title:", m_titleEdit);

    m_authorEdit = new QLineEdit(this);
    m_authorEdit->setPlaceholderText("Enter author/composer...");
    metadataLayout->addRow("Author:", m_authorEdit);

    m_copyrightEdit = new QLineEdit(this);
    m_copyrightEdit->setPlaceholderText("e.g., Public Domain, (c) 2020 Publisher");
    metadataLayout->addRow("Copyright:", m_copyrightEdit);

    m_ccliEdit = new QLineEdit(this);
    m_ccliEdit->setPlaceholderText("CCLI song number (optional)");
    metadataLayout->addRow("CCLI #:", m_ccliEdit);

    mainLayout->addWidget(metadataGroup);

    // Sections editor
    QGroupBox* sectionsGroup = new QGroupBox("Lyrics Sections", this);
    QHBoxLayout* sectionsLayout = new QHBoxLayout(sectionsGroup);

    // Left: Section list
    QVBoxLayout* listLayout = new QVBoxLayout();

    m_sectionList = new QListWidget(this);
    m_sectionList->setMinimumWidth(150);
    m_sectionList->setMaximumWidth(200);
    connect(m_sectionList, &QListWidget::currentRowChanged,
            this, [this](int) { onSectionSelectionChanged(); });
    listLayout->addWidget(m_sectionList);

    // Section management buttons
    QHBoxLayout* sectionButtonLayout = new QHBoxLayout();

    m_addSectionButton = new QPushButton("+", this);
    m_addSectionButton->setToolTip("Add new section");
    m_addSectionButton->setMaximumWidth(40);
    connect(m_addSectionButton, &QPushButton::clicked, this, &SongEditorDialog::onAddSection);
    sectionButtonLayout->addWidget(m_addSectionButton);

    m_removeSectionButton = new QPushButton("-", this);
    m_removeSectionButton->setToolTip("Remove selected section");
    m_removeSectionButton->setMaximumWidth(40);
    m_removeSectionButton->setEnabled(false);
    connect(m_removeSectionButton, &QPushButton::clicked, this, &SongEditorDialog::onRemoveSection);
    sectionButtonLayout->addWidget(m_removeSectionButton);

    m_moveUpButton = new QPushButton("\u2191", this);  // Up arrow
    m_moveUpButton->setToolTip("Move section up");
    m_moveUpButton->setMaximumWidth(40);
    m_moveUpButton->setEnabled(false);
    connect(m_moveUpButton, &QPushButton::clicked, this, &SongEditorDialog::onMoveUp);
    sectionButtonLayout->addWidget(m_moveUpButton);

    m_moveDownButton = new QPushButton("\u2193", this);  // Down arrow
    m_moveDownButton->setToolTip("Move section down");
    m_moveDownButton->setMaximumWidth(40);
    m_moveDownButton->setEnabled(false);
    connect(m_moveDownButton, &QPushButton::clicked, this, &SongEditorDialog::onMoveDown);
    sectionButtonLayout->addWidget(m_moveDownButton);

    listLayout->addLayout(sectionButtonLayout);
    sectionsLayout->addLayout(listLayout);

    // Right: Section editor
    QVBoxLayout* editorLayout = new QVBoxLayout();

    // Section type and label
    QHBoxLayout* sectionHeaderLayout = new QHBoxLayout();

    sectionHeaderLayout->addWidget(new QLabel("Type:"));
    m_sectionTypeCombo = new QComboBox(this);
    m_sectionTypeCombo->addItem("Verse", "verse");
    m_sectionTypeCombo->addItem("Chorus", "chorus");
    m_sectionTypeCombo->addItem("Bridge", "bridge");
    m_sectionTypeCombo->addItem("Pre-Chorus", "pre-chorus");
    m_sectionTypeCombo->addItem("Tag", "tag");
    m_sectionTypeCombo->addItem("Intro", "intro");
    m_sectionTypeCombo->addItem("Outro", "outro");
    m_sectionTypeCombo->addItem("Interlude", "interlude");   // these two come from imports
    m_sectionTypeCombo->addItem("Other", "misc");
    m_sectionTypeCombo->setEnabled(false);
    sectionHeaderLayout->addWidget(m_sectionTypeCombo);

    sectionHeaderLayout->addSpacing(16);

    sectionHeaderLayout->addWidget(new QLabel("Label:"));
    m_sectionLabelEdit = new QLineEdit(this);
    m_sectionLabelEdit->setPlaceholderText("e.g., Verse 1, Chorus");
    m_sectionLabelEdit->setEnabled(false);
    sectionHeaderLayout->addWidget(m_sectionLabelEdit);

    editorLayout->addLayout(sectionHeaderLayout);

    // Section text
    QLabel* textLabel = new QLabel("Lyrics:", this);
    editorLayout->addWidget(textLabel);

    m_sectionTextEdit = new QTextEdit(this);
    m_sectionTextEdit->setPlaceholderText("Enter section lyrics here...");
    m_sectionTextEdit->setEnabled(false);
    connect(m_sectionTextEdit, &QTextEdit::textChanged, this, &SongEditorDialog::onSectionTextChanged);
    editorLayout->addWidget(m_sectionTextEdit);

    QHBoxLayout* breaksLayout = new QHBoxLayout();
    m_ownBreaksCheck = new QCheckBox(tr("Choose slide breaks myself"), this);
    m_ownBreaksCheck->setToolTip(tr("For lyrics that don't make sense when split at the usual number of lines.\n"
                                    "The breaks are kept with the song and used every time."));
    connect(m_ownBreaksCheck, &QCheckBox::clicked, this, &SongEditorDialog::onOwnBreaksClicked);
    breaksLayout->addWidget(m_ownBreaksCheck);
    m_insertBreakButton = new QPushButton(tr("Insert Slide Break"), this);
    m_insertBreakButton->setToolTip(tr("Start a new slide at the cursor (Ctrl+Enter)"));
    // Not the button's own shortcut: that waits 100 ms, and the cursor may have
    // moved on by then
    connect(new QShortcut(QKeySequence("Ctrl+Return"), this), &QShortcut::activated, this, [this] {
        if (m_insertBreakButton->isEnabled()) onInsertBreak();
    });
    m_insertBreakButton->setFocusPolicy(Qt::NoFocus);   // the cursor stays in the lyrics
    m_insertBreakButton->setAutoDefault(false);
    connect(m_insertBreakButton, &QPushButton::clicked, this, &SongEditorDialog::onInsertBreak);
    breaksLayout->addWidget(m_insertBreakButton);
    breaksLayout->addStretch();
    m_slideCountLabel = new QLabel(this);
    m_slideCountLabel->setObjectName("slideCount");
    m_slideCountLabel->setStyleSheet(AppStyle::labelStyle(AppStyle::mutedTextColor()));
    breaksLayout->addWidget(m_slideCountLabel);
    editorLayout->addLayout(breaksLayout);
    m_ownBreaksCheck->setEnabled(false);
    m_insertBreakButton->setEnabled(false);

    sectionsLayout->addLayout(editorLayout, 1);
    mainLayout->addWidget(sectionsGroup, 1);

    // Help text
    QLabel* helpLabel = new QLabel(
        tr("Create a section for each verse, chorus, etc. Long ones are split as chosen in Settings > Songs. "
           "To split one differently, put --- on a line of its own where a new slide starts."),
        this
    );
    helpLabel->setStyleSheet(AppStyle::labelStyle(AppStyle::mutedTextColor()));
    helpLabel->setWordWrap(true);
    mainLayout->addWidget(helpLabel);

    // Dialog buttons
    QHBoxLayout* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch();

    m_okButton = new QPushButton("OK", this);
    m_okButton->setDefault(true);
    connect(m_okButton, &QPushButton::clicked, this, &SongEditorDialog::accept);
    buttonLayout->addWidget(m_okButton);

    m_cancelButton = new QPushButton("Cancel", this);
    connect(m_cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    buttonLayout->addWidget(m_cancelButton);

    mainLayout->addLayout(buttonLayout);
}

void SongEditorDialog::setSong(const Song& song)
{
    m_originalSong = song;

    // Set metadata
    m_titleEdit->setText(song.title());
    m_authorEdit->setText(song.author());
    m_copyrightEdit->setText(song.copyright());
    m_ccliEdit->setText(song.ccliNumber());

    // Copy sections
    m_sections = song.sections();
    m_currentSectionIndex = -1;

    updateSectionList();

    // Select first section if available
    if (!m_sections.isEmpty()) {
        m_sectionList->setCurrentRow(0);
    }
}

Song SongEditorDialog::song() const
{
    Song result = m_originalSong;

    result.setTitle(m_titleEdit->text().trimmed());
    result.setAuthor(m_authorEdit->text().trimmed());
    result.setCopyright(m_copyrightEdit->text().trimmed());
    result.setCcliNumber(m_ccliEdit->text().trimmed());

    // Need to save current section if editing
    // Note: This is const, so we need to work around it
    QList<SongSection> sections = m_sections;

    // Save current section if one is selected
    if (m_currentSectionIndex >= 0 && m_currentSectionIndex < sections.count()) {
        sections[m_currentSectionIndex] = shownSection();
    }

    result.setSections(sections);

    return result;
}

SongSection SongEditorDialog::shownSection() const
{
    SongSection section(m_sectionTypeCombo->currentData().toString(), m_sectionLabelEdit->text().trimmed(), {});
    section.setTextWithBreaks(m_sectionTextEdit->toPlainText(), m_ownBreaksCheck->isChecked());
    return section;
}

void SongEditorDialog::selectSection(int index)
{
    m_sectionList->setCurrentRow(index);
}

void SongEditorDialog::accept()
{
    // Ask here, while the editor is open. Afterwards the lyrics would be gone.
    if (m_titleEdit->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Missing Title"), tr("Please enter a title for the song."));
        m_titleEdit->setFocus();
        return;
    }
    QDialog::accept();
}

/// What the user can change in a song, without the spaces and line ends that
/// the editor cleans up by itself
static QStringList editableContent(const Song& song)
{
    QStringList content{song.title(), song.author(), song.copyright(), song.ccliNumber()};
    for (const SongSection& section : song.sections())
        content << section.type << section.label << section.textWithBreaks()
                << (section.breaks ? "own breaks" : "");
    for (QString& text : content)
        text = text.replace("\r\n", "\n").trimmed();
    return content;
}

void SongEditorDialog::reject()
{
    if (editableContent(song()) != editableContent(m_originalSong)) {
        const auto answer = QMessageBox::question(this, windowTitle(), tr("Discard your changes?"),
                                                  QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Discard) return;
    }
    QDialog::reject();
}

void SongEditorDialog::updateSectionList()
{
    m_sectionList->clear();

    for (const SongSection& section : m_sections) {
        m_sectionList->addItem(section.label);
    }
}

void SongEditorDialog::saveCurrentSection()
{
    if (m_currentSectionIndex < 0 || m_currentSectionIndex >= m_sections.count()) {
        return;
    }

    m_sections[m_currentSectionIndex] = shownSection();

    // Update list item text
    if (m_sectionList->item(m_currentSectionIndex)) {
        m_sectionList->item(m_currentSectionIndex)->setText(m_sections[m_currentSectionIndex].label);
    }
}

void SongEditorDialog::onSectionSelectionChanged()
{
    // Save current section before switching
    saveCurrentSection();

    int newIndex = m_sectionList->currentRow();

    // Update button states
    bool hasSelection = newIndex >= 0;
    m_removeSectionButton->setEnabled(hasSelection);
    m_moveUpButton->setEnabled(hasSelection && newIndex > 0);
    m_moveDownButton->setEnabled(hasSelection && newIndex < m_sections.count() - 1);

    // Enable/disable editor controls
    m_sectionTypeCombo->setEnabled(hasSelection);
    m_sectionLabelEdit->setEnabled(hasSelection);
    m_sectionTextEdit->setEnabled(hasSelection);
    m_ownBreaksCheck->setEnabled(hasSelection);
    m_insertBreakButton->setEnabled(hasSelection);

    if (!hasSelection) {
        m_currentSectionIndex = -1;
        m_sectionTypeCombo->setCurrentIndex(0);
        m_sectionLabelEdit->clear();
        m_ownBreaksCheck->setChecked(false);
        m_sectionTextEdit->clear();
        m_slideCountLabel->clear();
        return;
    }

    m_currentSectionIndex = newIndex;
    const SongSection& section = m_sections[newIndex];

    // Find and select the type in combo
    if (m_sectionTypeCombo->findData(section.type) < 0)
        m_sectionTypeCombo->addItem(section.type.isEmpty() ? tr("(none)") : section.type, section.type);
    m_sectionTypeCombo->setCurrentIndex(m_sectionTypeCombo->findData(section.type));

    m_sectionLabelEdit->setText(section.label);
    m_ownBreaksCheck->setChecked(section.breaks.has_value());
    m_sectionTextEdit->setPlainText(section.textWithBreaks());
}

void SongEditorDialog::onSectionTextChanged()
{
    if (m_currentSectionIndex < 0) return;
    const SongSection section = shownSection();
    if (section.breaks)
        m_ownBreaksCheck->setChecked(true);   // a break was typed
    const int slides = section.split(m_standardLines).count();
    m_slideCountLabel->setText(slides == 1 ? tr("1 slide") : tr("%1 slides").arg(slides));
}

/// Like typing: Ctrl+Z brings the old text back
static void replaceText(QTextEdit* edit, const QString& text)
{
    QTextCursor cursor(edit->document());
    cursor.select(QTextCursor::Document);
    cursor.insertText(text);
}

void SongEditorDialog::onOwnBreaksClicked(bool own)
{
    SongSection section = shownSection();
    if (own) {
        // Start with the usual breaks, to be moved or deleted
        section.breaks.emplace();
        const SongSection plain(section.type, section.label, section.text);
        int line = 0;
        for (const QStringList& lines : plain.split(m_standardLines)) {
            if (line > 0)
                section.breaks->append(line);
            line += lines.count();
        }
    } else {
        section.breaks.reset();
    }
    replaceText(m_sectionTextEdit, section.textWithBreaks());
    onSectionTextChanged();
}

void SongEditorDialog::onInsertBreak()
{
    // Before the line with the cursor, or after the last one if it is at its end
    QTextCursor cursor = m_sectionTextEdit->textCursor();
    const bool after = cursor.atBlockEnd() && !cursor.block().text().isEmpty();
    cursor.beginEditBlock();
    if (after) {
        cursor.insertText("\n---");
        if (!cursor.block().next().isValid())
            cursor.insertText("\n");
        else
            cursor.movePosition(QTextCursor::NextBlock);
    } else {
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.insertText("---\n");
    }
    cursor.endEditBlock();
    m_sectionTextEdit->setTextCursor(cursor);
    m_sectionTextEdit->setFocus();
}

void SongEditorDialog::onAddSection()
{
    // Save current section first
    saveCurrentSection();

    // Determine default label based on existing sections
    // (a verse in the middle may be missing)
    static const QRegularExpression numberAtEnd("\\d+$");
    int verseCount = 0;
    int highest = 0;
    for (const SongSection& s : m_sections) {
        if (s.type != "verse") continue;
        verseCount++;
        highest = qMax(highest, numberAtEnd.match(s.label).captured().toInt());
    }

    SongSection newSection;
    newSection.type = "verse";
    newSection.label = QString("Verse %1").arg(qMax(verseCount, highest) + 1);
    newSection.text = "";

    m_sections.append(newSection);
    updateSectionList();

    // Select the new section
    m_sectionList->setCurrentRow(m_sections.count() - 1);
}

void SongEditorDialog::onRemoveSection()
{
    if (m_currentSectionIndex < 0 || m_currentSectionIndex >= m_sections.count()) {
        return;
    }

    const int removed = m_currentSectionIndex;
    m_sections.removeAt(removed);
    m_currentSectionIndex = -1;   // the editor still shows the removed one

    updateSectionList();

    // Select the one that took its place
    if (!m_sections.isEmpty()) {
        m_sectionList->setCurrentRow(qMin(removed, int(m_sections.count()) - 1));
    } else {
        onSectionSelectionChanged();  // Clear the editor
    }
}

void SongEditorDialog::onMoveUp()
{
    if (m_currentSectionIndex <= 0) {
        return;
    }

    saveCurrentSection();

    moveCurrentSection(-1);
}

void SongEditorDialog::onMoveDown()
{
    if (m_currentSectionIndex < 0 || m_currentSectionIndex >= m_sections.count() - 1) {
        return;
    }

    saveCurrentSection();

    moveCurrentSection(1);
}

void SongEditorDialog::moveCurrentSection(int by)
{
    const int from = m_currentSectionIndex;
    m_sections.swapItemsAt(from, from + by);
    // The editor's text no longer belongs to this row. Selecting the new row
    // would save it there, over the lyrics of the other section.
    m_currentSectionIndex = -1;
    updateSectionList();
    m_sectionList->setCurrentRow(from + by);
}

} // namespace Clarity
