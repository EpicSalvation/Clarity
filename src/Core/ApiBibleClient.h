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
 * @brief Represents a single verse returned from the API.bible service
 */
struct ApiBibleVerse {
    int number;      ///< Verse number (1-indexed)
    QString text;    ///< Verse text content (plain text)
    QString richText;///< HTML with red letter markup: <span class="jesus">...</span>
    QString reference;///< E.g. "John 3:16", if the verses aren't from one passage
};

/**
 * @brief Represents a complete passage fetched from API.bible
 */
struct ApiBiblePassage {
    QString reference;           ///< Human-readable reference (e.g., "John 3:16")
    QList<ApiBibleVerse> verses; ///< Individual parsed verses
    QString fullText;            ///< Full passage text as returned by API
    QString copyright;           ///< Copyright notice for the Bible version
    QString bibleAbbreviation;   ///< Bible version abbreviation (e.g., "KJV")
    int verseCount = 0;          ///< Number of verses in the passage

    bool isValid() const { return !reference.isEmpty() && verseCount > 0; }
};

/**
 * @brief Represents a Bible version available through API.bible
 */
struct ApiBibleVersion {
    QString id;           ///< Bible ID used in API requests
    QString abbreviation; ///< Short code (e.g., "KJV", "ASV")
    QString name;         ///< Full display name
    QString language;     ///< Language name (e.g., "English")
    QString languageId;   ///< Language code (e.g., "eng")
    QString description;  ///< Description of the version
    QString copyright;    ///< Copyright statement
};

/**
 * @brief HTTP client for the API.bible service (api.scripture.api.bible v1)
 *
 * Handles authentication, request construction, and response parsing
 * for the API.bible passage and Bibles endpoints.
 *
 * API.bible hosts nearly 2500 Bible versions across 1600+ languages.
 * Authentication uses a custom 'api-key' header.
 *
 * @see https://docs.api.bible
 */
class ApiBibleClient : public QObject {
    Q_OBJECT

public:
    explicit ApiBibleClient(QObject* parent = nullptr);

    /**
     * @brief Set the API key for authentication
     * @param key API.bible key (obtained from scripture.api.bible)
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
     * @brief Fetch the list of available Bible versions (asynchronous)
     *
     * Results are delivered via biblesLoaded() or fetchError() signals.
     * Optionally filter by language.
     */
    void fetchBibles(const QString& languageFilter = "eng");

    /**
     * @brief Fetch a passage from API.bible (asynchronous)
     * @param bibleId The Bible version ID (e.g., "de4e12af7f28f599-02")
     * @param passageId Dot-delimited passage ID (e.g., "JHN.3.16-JHN.3.18")
     *
     * Results are delivered via passageFetched() or fetchError() signals.
     */
    void fetchPassage(const QString& bibleId, const QString& passageId);

    /**
     * @brief Search for passages in a Bible (asynchronous)
     * @param bibleId The Bible version ID
     * @param query Search query (can be a reference like "John 3:16" or keywords)
     *
     * Results are delivered via passageFetched() or fetchError() signals.
     */
    void searchPassage(const QString& bibleId, const QString& query);

    /**
     * @brief Forget the running passage request. No signal is emitted for it.
     *
     * Starting another one does this, too. A running request for the list of
     * Bibles continues, because the list is kept.
     */
    void cancel();

    /**
     * @brief Get the cached list of available Bibles
     */
    QList<ApiBibleVersion> cachedBibles() const { return m_cachedBibles; }

    /**
     * @brief Check if the Bibles list has been loaded
     */
    bool hasCachedBibles() const { return !m_cachedBibles.isEmpty(); }

signals:
    /**
     * @brief Emitted when the list of Bible versions is loaded
     */
    void biblesLoaded(const QList<Clarity::ApiBibleVersion>& bibles);

    /**
     * @brief Emitted when a passage is successfully fetched and parsed
     */
    void passageFetched(const Clarity::ApiBiblePassage& passage);

    /**
     * @brief Emitted when a fetch fails
     */
    void fetchError(const QString& errorMessage);

private:
    void onBiblesReply(QNetworkReply* reply);
    void onPassageReply(QNetworkReply* reply);
    void onSearchReply(QNetworkReply* reply);

    /// Sends a passage request, cancelling the previous one
    void get(const QUrl& url, void (ApiBibleClient::*onReply)(QNetworkReply*));

    /**
     * @brief Read the JSON of a reply
     * @return False if there is none. fetchError() was emitted then.
     */
    bool readReply(QNetworkReply* reply, QJsonObject& root);

    /**
     * @brief Build a network request with the API key header
     */
    QNetworkRequest buildRequest(const QUrl& url) const;

    /**
     * @brief Parse the Bibles list response
     */
    QList<ApiBibleVersion> parseBiblesResponse(const QJsonObject& root) const;

    /**
     * @brief Parse a passage response into an ApiBiblePassage
     */
    ApiBiblePassage parsePassageResponse(const QJsonObject& root) const;

    /**
     * @brief Parse a search response into an ApiBiblePassage
     */
    ApiBiblePassage parseSearchResponse(const QJsonObject& root) const;

    /**
     * @brief Parse one passage object (data of a passage reply, or a search result)
     */
    ApiBiblePassage parsePassage(const QJsonObject& passageObj) const;

    QNetworkAccessManager* m_networkManager;
    QPointer<QNetworkReply> m_reply;   ///< The running passage request
    QString m_baseUrl;
    int m_timeoutMs = 20000;
    QString m_apiKey;
    QList<ApiBibleVersion> m_cachedBibles;
};

} // namespace Clarity
