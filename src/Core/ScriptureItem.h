// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "PresentationItem.h"
#include "BibleDatabase.h"

namespace Clarity {

class SettingsManager;

/**
 * @brief A presentation item that displays a Bible scripture passage
 *
 * ScriptureItem stores a scripture reference string (e.g., "John 3:16-17")
 * and translation, then generates slides from the Bible database on demand.
 *
 * Options for slide generation:
 * - One verse per slide vs. entire passage on one slide
 * - Include/exclude verse references on each slide
 * - Include/exclude passage header slide
 */
class ScriptureItem : public PresentationItem {
    Q_OBJECT

public:
    explicit ScriptureItem(QObject* parent = nullptr);
    ScriptureItem(const QString& reference, const QString& translation,
                  BibleDatabase* database, QObject* parent = nullptr);

    // PresentationItem interface
    ItemType type() const override { return ScriptureItemType; }
    QString displayName() const override;
    QString displaySubtitle() const override;
    QList<Slide> generateSlides() const override;

    // Scripture reference
    /**
     * @brief Get the scripture reference string
     */
    QString reference() const { return m_reference; }

    /**
     * @brief Set the scripture reference string
     */
    void setReference(const QString& reference);

    /**
     * @brief Get the translation (e.g., "KJV", "WEB")
     */
    QString translation() const { return m_translation; }

    /**
     * @brief Set the translation
     */
    void setTranslation(const QString& translation);

    /**
     * @brief Get the Bible database (may be null)
     */
    BibleDatabase* bibleDatabase() const { return m_bibleDatabase; }

    /**
     * @brief Set the Bible database for lookups
     */
    void setBibleDatabase(BibleDatabase* database);

    /**
     * @brief Get the settings manager (may be null)
     */
    SettingsManager* settingsManager() const { return m_settingsManager; }

    /**
     * @brief Set the settings manager for red letter settings
     */
    void setSettingsManager(SettingsManager* settings);

    // Slide generation options
    /**
     * @brief Whether to put each verse on its own slide
     */
    bool oneVersePerSlide() const { return m_oneVersePerSlide; }
    void setOneVersePerSlide(bool onePerSlide);

    /**
     * @brief Whether to include verse references on each slide
     */
    bool includeVerseReferences() const { return m_includeVerseReferences; }
    void setIncludeVerseReferences(bool include);

    /**
     * @brief Whether to include a header slide with the full reference
     */
    bool includeHeaderSlide() const { return m_includeHeaderSlide; }
    void setIncludeHeaderSlide(bool include);

    /// True if the verses can't be shown because the translation isn't
    /// installed. Only happens with files of older versions, see m_verses.
    bool isTranslationMissing() const;

    // JSON serialization
    QJsonObject toJson() const override;

    /**
     * @brief Create a ScriptureItem from JSON
     * @param json JSON object with type="scripture"
     * @param database Bible database for looking up verses
     * @param settings Settings manager for red letter settings (optional)
     * @return New ScriptureItem or nullptr on error
     */
    static ScriptureItem* fromJson(const QJsonObject& json, BibleDatabase* database, SettingsManager* settings = nullptr);

private:
    const QList<BibleVerse>& verses() const;

    /// The passage, once it was looked up. Saved with the presentation, so that
    /// it shows the same words on a computer without this translation.
    mutable QList<BibleVerse> m_verses;

    QString m_reference;
    QString m_translation;
    BibleDatabase* m_bibleDatabase;
    SettingsManager* m_settingsManager;

    // Generation options
    bool m_oneVersePerSlide;
    bool m_includeVerseReferences;
    bool m_includeHeaderSlide;
};

} // namespace Clarity
