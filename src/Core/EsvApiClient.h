// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>

namespace Clarity {

/**
 * @brief Represents a single verse returned from the ESV API
 */
struct EsvVerse {
    int number;      ///< Verse number (1-indexed)
    QString text;    ///< Verse text content
};

/**
 * @brief Represents a complete passage fetched from the ESV API
 */
struct EsvPassage {
    QString canonical;       ///< Canonical reference (e.g., "John 3:16-17")
    QList<EsvVerse> verses;  ///< Individual parsed verses
    QString fullText;        ///< Full passage text as returned by API
    QString copyright;       ///< Copyright notice (required by ESV terms)
    int verseCount = 0;      ///< Number of verses in the passage

    bool isValid() const { return !canonical.isEmpty() && verseCount > 0; }
};

/**
 * @brief HTTP client for the ESV Bible API (api.esv.org v3)
 *
 * Handles authentication, request construction, and response parsing
 * for the ESV passage text endpoint.
 *
 * ESV API usage restrictions (the dialog warns about the first):
 * - Max 500 cached verses at any time
 * - Max 5,000 queries/day, 1,000/hour, 60/minute
 * - Cached content should be periodically flushed
 *
 * @see https://api.esv.org/docs/passage-text/
 */
class EsvApiClient : public QObject {
    Q_OBJECT

public:
    explicit EsvApiClient(QObject* parent = nullptr);

    /**
     * @brief Set the API key for authentication
     * @param key ESV API key (obtained from api.esv.org)
     */
    void setApiKey(const QString& key);

    /// Where to send requests, if not to the real service
    void setBaseUrl(const QString& url) { m_baseUrl = url; }

    /// How long to wait for the service before giving up
    void setTimeout(int ms) { m_timeoutMs = ms; }

    /**
     * @brief Get the current API key
     */
    QString apiKey() const { return m_apiKey; }

    /**
     * @brief Check if a valid API key is configured
     */
    bool hasApiKey() const { return !m_apiKey.trimmed().isEmpty(); }

    /**
     * @brief Fetch a passage from the ESV API (asynchronous)
     * @param reference Bible reference (e.g., "John 3:16", "Romans 8:28-30")
     *
     * Results are delivered via passageFetched() or fetchError() signals.
     * A request that is still running is cancelled.
     */
    void fetchPassage(const QString& reference);

    /**
     * @brief Forget the running request. No signal is emitted for it.
     */
    void cancel();

    /**
     * @brief Get the number of ESV verses in the open presentation
     *
     * Per ESV API terms, applications may not cache more than 500 verses.
     */
    int cachedVerseCount() const { return m_cachedVerseCount; }

    /**
     * @brief Set the number of ESV verses in the open presentation
     */
    void setCachedVerseCount(int count) { m_cachedVerseCount = count; }

    /**
     * @brief Check if adding more verses would exceed the 500-verse cache limit
     */
    bool wouldExceedCacheLimit(int additionalVerses) const;

    /**
     * @brief Maximum number of verses allowed to be cached (ESV API terms)
     */
    static constexpr int MAX_CACHED_VERSES = 500;

signals:
    /**
     * @brief Emitted when a passage is successfully fetched and parsed
     */
    void passageFetched(const Clarity::EsvPassage& passage);

    /**
     * @brief Emitted when a fetch fails
     */
    void fetchError(const QString& errorMessage);

private:
    void onNetworkReply(QNetworkReply* reply);

    /**
     * @brief Parse the API JSON response into an EsvPassage
     */
    EsvPassage parseResponse(const QJsonObject& root) const;

    /**
     * @brief Parse verse text with [N] markers into individual verses
     */
    QList<EsvVerse> parseVerses(const QString& passageText) const;

    QNetworkAccessManager* m_networkManager;
    QPointer<QNetworkReply> m_reply;   ///< The running request
    QString m_baseUrl;
    int m_timeoutMs = 20000;
    QString m_apiKey;
    int m_cachedVerseCount;
};

} // namespace Clarity
