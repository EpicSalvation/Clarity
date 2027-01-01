// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "PresentationItem.h"
#include "Song.h"
#include "SongLibrary.h"

namespace Clarity { class SettingsManager; }

namespace Clarity {

/**
 * @brief A presentation item that references a song from the library
 *
 * SongItem stores a reference to a song (by ID) and generates slides
 * from the song data on demand. This allows:
 * - Songs to be updated in the library and presentations reflect changes
 * - Different presentations to use the same song with different styles
 * - Per-item options like title slide inclusion, section labels
 *
 * The item also keeps a copy of the song, which is saved in the presentation
 * file. It is shown if the library doesn't have the song: because it was
 * deleted, or because the file was made on another computer. IDs alone can't
 * tell, since every library counts from 1 (see SongLibrary::findSaved()).
 */
class SongItem : public PresentationItem {
    Q_OBJECT

public:
    explicit SongItem(QObject* parent = nullptr);
    SongItem(int songId, SongLibrary* library, QObject* parent = nullptr);

    // PresentationItem interface
    ItemType type() const override { return SongItemType; }
    QString displayName() const override;
    QString displaySubtitle() const override;
    QList<Slide> generateSlides() const override;

    // Song reference
    /**
     * @brief Get the referenced song ID
     */
    int songId() const { return m_songId; }

    /**
     * @brief Set the referenced song ID
     */
    void setSongId(int songId);

    /**
     * @brief Get the song library (may be null)
     */
    SongLibrary* songLibrary() const { return m_songLibrary; }

    /**
     * @brief Set the song library for lookups
     */
    void setSongLibrary(SongLibrary* library);

    /**
     * @brief Check if the referenced song exists in the library
     */
    bool songExists() const;

    /**
     * @brief Get the referenced song (empty song if not found)
     */
    Song song() const;

    /// False if the copy is shown
    bool isInLibrary() const;

    // Slide generation options
    /**
     * @brief Whether to include a title slide at the beginning
     */
    bool includeTitleSlide() const { return m_includeTitleSlide; }
    void setIncludeTitleSlide(bool include);

    /**
     * @brief Whether to include section labels (Verse 1, Chorus, etc.)
     */
    bool includeSectionLabels() const { return m_includeSectionLabels; }
    void setIncludeSectionLabels(bool include);

    /**
     * @brief Maximum lines per slide (0 = no limit, use section as-is)
     */
    int maxLinesPerSlide() const { return m_maxLinesPerSlide; }
    void setMaxLinesPerSlide(int maxLines);

    // Section order management (per-presentation, doesn't modify library song)

    /**
     * @brief Get the section order (custom or natural)
     * @return List of section indices into Song::sections()
     */
    QList<int> sectionOrder() const;

    /**
     * @brief Get the number of sections in the current order
     */
    int sectionCount() const;

    /**
     * @brief Map a slide-in-item index to its section order position
     * @param slideInItem 0-based slide index within this item
     * @return Section order position, or -1 if title slide or invalid
     */
    int sectionOrderIndexForSlide(int slideInItem) const;

    /**
     * @brief Get the section label for a given order position
     */
    QString sectionLabelAt(int orderIndex) const;

    /**
     * @brief Move a section from one order position to another
     */
    void moveSongSection(int from, int to);

    /**
     * @brief Duplicate a section at the given order position
     */
    void duplicateSongSection(int orderIndex);

    /**
     * @brief Remove a section at the given order position
     * @return true if removed, false if only 1 section remains
     */
    bool removeSongSection(int orderIndex);

    /**
     * @brief Delete the title slide, or the section that a slide belongs to
     * @return false if nothing would be left of the song; it is then unchanged
     */
    bool removeSlide(int slideInItem);

    // Settings manager (for CCLI display on title slides)
    SettingsManager* settingsManager() const { return m_settingsManager; }
    void setSettingsManager(SettingsManager* settings);

    // JSON serialization
    QJsonObject toJson() const override;

    /**
     * @brief Create a SongItem from JSON
     * @param json JSON object with type="song"
     * @param library Song library for looking up songs
     * @param settings Settings manager for CCLI display (optional)
     * @return New SongItem or nullptr on error
     */
    static SongItem* fromJson(const QJsonObject& json, SongLibrary* library, SettingsManager* settings = nullptr);

private slots:
    /**
     * @brief Handle song updates from the library
     */
    void onSongUpdated(int id);

    /**
     * @brief Handle song removal from the library
     */
    void onSongRemoved(int id);

private:
    /// Put sections in a new order, given as positions in the current order.
    /// Every change goes through here so that edited slides move along.
    void rearrangeSections(const QList<int>& positions);

    /// Update the copy from the library, if the song is there
    void refreshCopy();
    /// Go back to the natural order if the custom one no longer fits the song
    void validateSectionOrder();

    int m_songId;
    Song m_copy;   ///< Without its usage history
    SongLibrary* m_songLibrary;
    SettingsManager* m_settingsManager;

    // Generation options
    bool m_includeTitleSlide;
    bool m_includeSectionLabels;
    int m_maxLinesPerSlide;
    bool m_splitEvenly = true;   ///< False in files of older versions: 4 + 2 lines, not 3 + 3

    // Custom section order (per-presentation)
    QList<int> m_sectionOrder;
    bool m_hasCustomSectionOrder;
};

} // namespace Clarity
