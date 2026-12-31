// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SongLibrary.h"
#include <QJsonDocument>
#include <QUuid>
#include <QJsonArray>
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>
#include <algorithm>
#include <QDebug>

namespace Clarity {

SongLibrary::SongLibrary(QObject* parent)
    : QObject(parent)
    , m_storage(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
                    + "/Clarity/songs.json",
                "songs")
    , m_nextId(1)
{
    qDebug() << "Song library path:" << m_storage.path();
}

SongLibrary::~SongLibrary()
{
    // Auto-save on destruction
    saveLibrary();
}

bool SongLibrary::loadLibrary()
{
    QJsonObject root;
    if (!m_storage.load(root))
        return false;
    // No file yet: a new, empty library
    if (root.isEmpty())
        return true;

    QString version = root["version"].toString();

    if (version != "1.0") {
        qWarning() << "Unknown song library version:" << version;
        // Continue anyway, try to load what we can
    }

    m_nextId = root["nextId"].toInt(1);

    m_songs.clear();
    bool newUids = false;
    QJsonArray songsArray = root["songs"].toArray();
    for (const QJsonValue& value : songsArray) {
        Song song = Song::fromJson(value.toObject());
        // Libraries of older versions have none, and copying the library file
        // by hand can produce duplicates
        if (song.uid().isEmpty() || hasUid(song.uid())) {
            song.setUid(QUuid::createUuid().toString(QUuid::WithoutBraces));
            newUids = true;
        }
        m_songs.append(song);

        // Ensure nextId is higher than any existing ID
        if (song.id() >= m_nextId) {
            m_nextId = song.id() + 1;
        }
    }

    qDebug() << "Loaded" << m_songs.count() << "songs from library";
    // Now, not at the next edit: presentations saved from here on refer to them
    if (newUids)
        saveLibrary();
    emit libraryLoaded();
    return true;
}

bool SongLibrary::saveLibrary()
{
    QJsonObject root;
    root["version"] = "1.0";
    root["nextId"] = m_nextId;

    QJsonArray songsArray;
    for (const Song& song : m_songs) {
        songsArray.append(song.toJson());
    }
    root["songs"] = songsArray;

    if (!m_storage.save(root))
        return false;

    qDebug() << "Saved" << m_songs.count() << "songs to library";
    return true;
}

Song SongLibrary::getSong(int id) const
{
    for (const Song& song : m_songs) {
        if (song.id() == id) {
            return song;
        }
    }
    return Song();  // Empty song
}

int SongLibrary::indexOf(int id) const
{
    for (int i = 0; i < m_songs.count(); ++i) {
        if (m_songs[i].id() == id) {
            return i;
        }
    }
    return -1;
}

int SongLibrary::addSong(const Song& song)
{
    Song newSong = song;
    int id = nextId();
    newSong.setId(id);
    // A song from a presentation file keeps its identity
    if (newSong.uid().isEmpty() || hasUid(newSong.uid()))
        newSong.setUid(QUuid::createUuid().toString(QUuid::WithoutBraces));

    if (!newSong.addedDate().isValid()) {
        newSong.setAddedDate(QDateTime::currentDateTime());
    }

    m_songs.append(newSong);
    emit songAdded(id);
    return id;
}

bool SongLibrary::updateSong(int id, const Song& song)
{
    int index = indexOf(id);
    if (index < 0) {
        return false;
    }

    Song updated = song;
    updated.setId(id);  // Preserve both, whatever the editor made of them
    updated.setUid(m_songs[index].uid());
    updated.setModified(updated.hasSameContent(m_songs[index]) ? m_songs[index].modified()
                                                               : QDateTime::currentDateTimeUtc());
    // The uses belong to the library. Imported songs have none, and a copy that
    // was open in the editor may have missed some.
    updated.setUsageHistory(m_songs[index].usageHistory());
    updated.setLastUsed(m_songs[index].lastUsed());
    m_songs[index] = updated;
    emit songUpdated(id);
    return true;
}

bool SongLibrary::removeSong(int id)
{
    int index = indexOf(id);
    if (index < 0) {
        return false;
    }

    m_songs.removeAt(index);
    emit songRemoved(id);
    return true;
}

QList<Song> SongLibrary::search(const QString& query) const
{
    QList<Song> results;

    if (query.isEmpty()) {
        return m_songs;  // Return all if no query
    }

    QString lowerQuery = query.toLower();

    for (const Song& song : m_songs) {
        // Search in title
        if (song.title().toLower().contains(lowerQuery)) {
            results.append(song);
            continue;
        }

        // Search in author
        if (song.author().toLower().contains(lowerQuery)) {
            results.append(song);
            continue;
        }

        // Search in lyrics
        if (song.allLyrics().toLower().contains(lowerQuery)) {
            results.append(song);
            continue;
        }

        // Search in CCLI number
        if (song.ccliNumber().contains(query)) {
            results.append(song);
            continue;
        }
    }

    return results;
}

QList<Song> SongLibrary::recentSongs(int count) const
{
    // Filter songs that have been used
    QList<Song> used;
    for (const Song& song : m_songs) {
        if (song.lastUsed().isValid()) {
            used.append(song);
        }
    }

    // Sort by last used date (most recent first)
    std::sort(used.begin(), used.end(), [](const Song& a, const Song& b) {
        return a.lastUsed() > b.lastUsed();
    });

    // Return up to count songs
    if (used.count() <= count) {
        return used;
    }
    return used.mid(0, count);
}

void SongLibrary::markAsUsed(int id)
{
    int index = indexOf(id);
    if (index >= 0) {
        m_songs[index].setLastUsed(QDateTime::currentDateTime());
        emit songUpdated(id);
    }
}

void SongLibrary::recordUsage(int id, const QString& eventName)
{
    int index = indexOf(id);
    if (index >= 0) {
        SongUsage usage(QDateTime::currentDateTime(), eventName);
        // Without songUpdated(): the song itself is the same. Presentations
        // would rebuild its slides and ask to be saved.
        m_songs[index].addUsage(usage);
        qDebug() << "SongLibrary: Recorded usage for song" << id << "event:" << eventName;
    }
}

Song SongLibrary::importFromFile(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "Failed to open file for import:" << file.errorString();
        return Song();
    }

    QString content = QString::fromUtf8(file.readAll());
    file.close();

    QFileInfo fileInfo(filePath);
    QString suffix = fileInfo.suffix().toLower();
    QString baseName = fileInfo.baseName();

    Song song;

    // Auto-detect format by content first
    QString trimmedContent = content.trimmed();

    // USR format: starts with [File]
    if (trimmedContent.startsWith("[File]", Qt::CaseInsensitive)) {
        qDebug() << "Detected USR format by content";
        song = Song::fromUsrFile(content);
    }
    // OpenLyrics XML: starts with <?xml or <song
    else if (trimmedContent.startsWith("<?xml") || trimmedContent.startsWith("<song")) {
        qDebug() << "Detected OpenLyrics XML format by content";
        song = Song::fromOpenLyrics(content);
    }
    // Fall back to extension-based detection
    else if (suffix == "usr") {
        qDebug() << "Using USR format based on extension";
        song = Song::fromUsrFile(content);
    }
    else if (suffix == "xml") {
        qDebug() << "Using OpenLyrics format based on extension";
        song = Song::fromOpenLyrics(content);
    }
    else {
        // Default to plain text (handles .txt and unknown formats)
        qDebug() << "Using plain text format for:" << suffix;
        song = Song::fromPlainText(content, baseName);
    }

    return song;
}

QList<Song> SongLibrary::findByCcliNumber(const QString& ccliNumber) const
{
    QList<Song> results;

    if (ccliNumber.isEmpty()) {
        return results;
    }

    for (const Song& song : m_songs) {
        if (song.ccliNumber() == ccliNumber) {
            results.append(song);
        }
    }

    return results;
}

void SongLibrary::addSamples(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qDebug() << "No sample songs at" << path;
        return;
    }
    const QJsonArray songs = QJsonDocument::fromJson(file.readAll()).object()["songs"].toArray();
    if (songs.isEmpty())
        qWarning() << "No songs in the sample library" << path;
    // Presentations of older versions only have the number of a song. Numbers far
    // away from theirs make sure that, on a new computer, such a song is
    // reported as missing and not replaced by a sample.
    m_nextId = qMax(m_nextId, 1000001);
    for (const QJsonValue& value : songs) {
        Song song = Song::fromJson(value.toObject());
        song.setAddedDate(QDateTime());   // now, not when the sample was written
        addSong(song);
    }
    saveLibrary();
}

int SongLibrary::findSaved(const Song& copy) const
{
    for (const Song& song : m_songs) {
        if (copy.uid().isEmpty() || song.uid() != copy.uid())
            continue;
        // Corrected on the other computer after this library got the song:
        // showing ours would bring the mistake back
        const bool copyIsNewer = copy.modified().isValid()
            && (!song.modified().isValid() || copy.modified() > song.modified());
        if (!copyIsNewer || song.hasSameContent(copy))
            return song.id();
    }
    for (const Song& song : m_songs) {
        if (song.hasSameContent(copy))
            return song.id();
    }
    return -1;
}

int SongLibrary::findSameWork(const Song& song) const
{
    const QList<Song> sameNumber = findByCcliNumber(song.ccliNumber());
    if (!sameNumber.isEmpty())
        return sameNumber.first().id();
    for (const Song& other : m_songs) {
        // Two different numbers are two different songs, even with one title
        const bool numbersDiffer = !song.ccliNumber().isEmpty() && !other.ccliNumber().isEmpty();
        if (!numbersDiffer && other.title().compare(song.title(), Qt::CaseInsensitive) == 0
            && other.author().compare(song.author(), Qt::CaseInsensitive) == 0)
            return other.id();
    }
    return -1;
}

bool SongLibrary::hasUid(const QString& uid) const
{
    for (const Song& song : m_songs) {
        if (song.uid() == uid)
            return true;
    }
    return false;
}

int SongLibrary::nextId()
{
    return m_nextId++;
}

} // namespace Clarity
