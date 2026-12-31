// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "JsonLibraryFile.h"
#include "Song.h"
#include <QObject>
#include <QList>
#include <QString>

namespace Clarity {

/**
 * @brief Manages a persistent collection of songs
 *
 * The SongLibrary stores songs in a JSON file in the user's
 * config directory. It provides methods for:
 * - Adding, updating, and removing songs
 * - Searching by title, author, or lyrics
 * - Importing songs from files
 * - Tracking recently used songs
 */
class SongLibrary : public QObject {
    Q_OBJECT

public:
    explicit SongLibrary(QObject* parent = nullptr);
    ~SongLibrary();

    /**
     * @brief Load the library from disk
     * @return true if loaded successfully (or file doesn't exist yet)
     */
    bool loadLibrary();

    /**
     * @brief Save the library to disk
     * @return true if saved successfully
     */
    bool saveLibrary();

    /**
     * @brief Get all songs in the library
     */
    QList<Song> allSongs() const { return m_songs; }

    /**
     * @brief Get song count
     */
    int songCount() const { return m_songs.count(); }

    /**
     * @brief Get a song by ID
     * @param id Song ID
     * @return Song object (empty title if not found)
     */
    Song getSong(int id) const;

    /**
     * @brief Get song index by ID
     * @param id Song ID
     * @return Index in list, or -1 if not found
     */
    int indexOf(int id) const;

    /**
     * @brief Add a new song to the library
     * @param song Song to add (ID will be assigned automatically)
     * @return Assigned song ID
     */
    int addSong(const Song& song);

    /**
     * @brief Update an existing song
     * @param id Song ID
     * @param song Updated song data
     * @return true if song was found and updated
     */
    bool updateSong(int id, const Song& song);

    /**
     * @brief Remove a song from the library
     * @param id Song ID
     * @return true if song was found and removed
     */
    bool removeSong(int id);

    /**
     * @brief Search songs by query string
     * @param query Search text (matches title, author, and lyrics)
     * @return List of matching songs
     */
    QList<Song> search(const QString& query) const;

    /**
     * @brief Get recently used songs
     * @param count Maximum number of songs to return
     * @return List of songs sorted by last used date (most recent first)
     */
    QList<Song> recentSongs(int count = 10) const;

    /**
     * @brief Mark a song as recently used
     * @param id Song ID
     */
    void markAsUsed(int id);

    /**
     * @brief Record a song usage for CCLI reporting
     * @param id Song ID
     * @param eventName Optional event name (e.g., "Sunday Service")
     *
     * This adds a SongUsage record to the song's usage history,
     * which can be used for generating CCLI reports.
     */
    void recordUsage(int id, const QString& eventName = QString());

    /**
     * @brief Import a song from a file
     * @param filePath Path to the file
     * @return Imported song (empty title if import failed)
     *
     * Supported formats:
     * - .xml (OpenLyrics)
     * - .txt (plain text with section markers, including SongSelect format)
     * - .usr (SongSelect USR format)
     *
     * Format is auto-detected by content when possible.
     */
    Song importFromFile(const QString& filePath);

    /**
     * @brief Find songs by CCLI number
     * @param ccliNumber CCLI number to search for
     * @return List of songs with matching CCLI number (usually 0 or 1)
     */
    QList<Song> findByCcliNumber(const QString& ccliNumber) const;

    /// Adds the songs of another library file, if there is one at @p path.
    /// The file itself belongs to the program folder and is only read.
    void addSamples(const QString& path);

    /**
     * @brief Find the song that a presentation file has a copy of
     *
     * Either the same song, unless its lyrics are older than the copy, or one with
     * exactly the same title and lyrics. Never just a similar one: its lyrics
     * would replace what was prepared.
     * @return The song's ID, or -1
     */
    int findSaved(const Song& copy) const;

    /**
     * @brief Find a song that is the same work, although its lyrics may differ
     *
     * Good enough for counting its use, not for showing it.
     * @return The song's ID, or -1
     */
    int findSameWork(const Song& song) const;

    /**
     * @brief The file behind this library, for reporting load problems
     */
    const JsonLibraryFile& storage() const { return m_storage; }

signals:
    /**
     * @brief Emitted when a song is added
     */
    void songAdded(int id);

    /**
     * @brief Emitted when a song is updated
     */
    void songUpdated(int id);

    /**
     * @brief Emitted when a song is removed
     */
    void songRemoved(int id);

    /**
     * @brief Emitted when the library is loaded
     */
    void libraryLoaded();

private:
    /**
     * @brief Generate next unique song ID
     */
    int nextId();

    bool hasUid(const QString& uid) const;

    QList<Song> m_songs;
    JsonLibraryFile m_storage;
    int m_nextId;
};

} // namespace Clarity
