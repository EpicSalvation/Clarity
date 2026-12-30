// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QJsonObject>
#include <QString>

namespace Clarity {

/**
 * @brief Loads and saves one of Clarity's JSON library files without ever
 *        destroying data it could not read
 *
 * WHY THIS EXISTS: songs.json, slidegroups.json, themes.json and the media
 * index each had their own load/save code, and all of it treated "I couldn't
 * read this file" the same as "this library is empty". The next save (for songs,
 * simply closing the app) then replaced the user's whole library with an empty
 * one. One damaged byte was enough.
 *
 * HOW IT PREVENTS THAT: load() remembers what happened, and save() acts on it:
 *
 *  - The file's contents are damaged: the file is renamed to
 *    "<name>.damaged-<timestamp>" so it can be repaired later. The library
 *    starts empty and saves normally, because nothing is left to overwrite.
 *  - The file can't be opened (locked, no permission), or can't be renamed: it
 *    may well be healthy, so it stays put and every save() is refused until the
 *    next successful load().
 *  - load() was never called: save() refuses to replace an existing file.
 *
 * Owners expose this object so that ControlWindow can tell the user what
 * happened; a log message alone would go unnoticed.
 */
class JsonLibraryFile {
public:
    enum class Status {
        NotLoaded,   ///< load() has not been called
        Ready,       ///< Loaded, or there is no file yet
        SetAside,    ///< Was damaged; now preserved at preservedPath()
        Unavailable  ///< Could not be read or set aside; saves are refused
    };

    /**
     * @param path Full path of the library file
     * @param listKey Name of the top-level array every valid file of this kind
     *        contains (e.g. "songs"). Used to recognize files that are valid
     *        JSON but not actually a library.
     */
    JsonLibraryFile(const QString& path, const QString& listKey);

    /**
     * @brief Read the library
     * @param root Receives the file's contents; left empty if there are none
     * @return true if loaded, or if the file doesn't exist yet
     */
    bool load(QJsonObject& root);

    /**
     * @brief Atomically replace the library
     * @return false if writing failed, or was refused to protect unread data
     */
    bool save(const QJsonObject& root);

    QString path() const { return m_path; }
    Status status() const { return m_status; }

    /// Where a damaged file was moved to (only for Status::SetAside)
    QString preservedPath() const { return m_preservedPath; }

private:
    bool setAsideDamagedFile();

    QString m_path;
    QString m_listKey;
    Status m_status = Status::NotLoaded;
    QString m_preservedPath;
};

} // namespace Clarity
