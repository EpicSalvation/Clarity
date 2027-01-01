// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "MediaLibrary.h"
#include <QStandardPaths>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <QDebug>
#include <QCryptographicHash>

namespace Clarity {
namespace {

/// Compares the whole files. Pictures of the same size often start alike, for
/// example uncompressed ones with the same color along one edge.
bool sameContent(const QString& path1, const QString& path2)
{
    QFile file1(path1), file2(path2);
    if (!file1.open(QIODevice::ReadOnly) || !file2.open(QIODevice::ReadOnly)
        || file1.size() != file2.size())
        return false;
    while (!file1.atEnd()) {
        const QByteArray part = file1.read(1024 * 1024);
        if (part.isEmpty() || part != file2.read(1024 * 1024))
            return false;
    }
    return true;
}

} // namespace

MediaLibrary::MediaLibrary(QObject* parent)
    : QObject(parent)
    // The library lives in the user's app data directory
    , m_libraryPath(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                    + "/MediaLibrary")
    , m_index(m_libraryPath + "/index.json", "items")
{
    ensureDirectoriesExist();
    loadIndex();
}

void MediaLibrary::ensureDirectoriesExist()
{
    QDir dir;

    // Create main library directory
    if (!dir.exists(m_libraryPath)) {
        if (!dir.mkpath(m_libraryPath)) {
            qWarning() << "Failed to create media library directory:" << m_libraryPath;
        }
    }

    // Create images subdirectory
    QString imgPath = imagesPath();
    if (!dir.exists(imgPath)) {
        if (!dir.mkpath(imgPath)) {
            qWarning() << "Failed to create images directory:" << imgPath;
        }
    }

    // Create videos subdirectory
    QString vidPath = videosPath();
    if (!dir.exists(vidPath)) {
        if (!dir.mkpath(vidPath)) {
            qWarning() << "Failed to create videos directory:" << vidPath;
        }
    }
}

QString MediaLibrary::imagesPath() const
{
    return m_libraryPath + "/images";
}

QString MediaLibrary::videosPath() const
{
    return m_libraryPath + "/videos";
}

void MediaLibrary::loadIndex()
{
    QJsonObject root;
    if (!m_index.load(root))
        return;

    m_items.clear();
    QJsonArray items = root["items"].toArray();

    for (const QJsonValue& value : items) {
        QJsonObject obj = value.toObject();
        MediaItem item;
        item.id = obj["id"].toString();
        item.filename = obj["filename"].toString();
        item.libraryPath = obj["libraryPath"].toString();
        item.type = obj["type"].toString() == "video" ? Video : Image;
        item.dateAdded = QDateTime::fromString(obj["dateAdded"].toString(), Qt::ISODate);
        item.fileSize = obj["fileSize"].toVariant().toLongLong();

        // The paths are absolute, so they are wrong if the library was copied
        // to another computer or the user's folder has a new name
        if (!QFile::exists(item.libraryPath)) {
            const QString name = item.libraryPath.section('/', -1);
            if (!name.isEmpty())
                item.libraryPath = (item.type == Video ? videosPath() : imagesPath()) + '/' + name;
        }

        // Verify file still exists
        if (QFileInfo(item.libraryPath).isFile()) {
            m_items.append(item);
        }
    }

    qDebug() << "Loaded media library with" << m_items.size() << "items";
}

void MediaLibrary::saveIndex()
{
    QJsonArray items;
    for (const MediaItem& item : m_items) {
        QJsonObject obj;
        obj["id"] = item.id;
        obj["filename"] = item.filename;
        obj["libraryPath"] = item.libraryPath;
        obj["type"] = item.type == Video ? "video" : "image";
        obj["dateAdded"] = item.dateAdded.toString(Qt::ISODate);
        obj["fileSize"] = item.fileSize;
        items.append(obj);
    }

    QJsonObject root;
    root["version"] = "1.0";
    root["items"] = items;

    m_index.save(root);   // logs its own failures
}

QString MediaLibrary::generateUniqueFilename(const QString& originalName, MediaType type)
{
    QFileInfo info(originalName);
    QString baseName = info.completeBaseName();
    QString extension = info.suffix().toLower();

    // Sanitize base name (remove special characters)
    baseName.replace(QRegularExpression("[^a-zA-Z0-9_-]"), "_");
    if (baseName.isEmpty()) {
        baseName = "media";
    }

    QString targetDir = (type == Video) ? videosPath() : imagesPath();
    QString targetPath = targetDir + "/" + baseName + "." + extension;

    // If file doesn't exist, use as-is
    if (!QFile::exists(targetPath)) {
        return targetPath;
    }

    // Otherwise, add a number suffix
    int counter = 1;
    while (QFile::exists(targetPath)) {
        targetPath = targetDir + "/" + baseName + "_" + QString::number(counter) + "." + extension;
        counter++;
    }

    return targetPath;
}

QString MediaLibrary::fingerprint(const QString& path)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray hash =
        QCryptographicHash::hash(file.read(65536), QCryptographicHash::Sha256).toHex();
    return QString::number(file.size()) + '-' + QString::fromLatin1(hash);
}

QString MediaLibrary::findByFingerprint(const QString& fingerprint) const
{
    if (fingerprint.isEmpty())
        return QString();
    for (const MediaItem& item : m_items) {
        // Comparing the size first avoids opening most files
        if (fingerprint.startsWith(QString::number(item.fileSize) + '-')
            && MediaLibrary::fingerprint(item.libraryPath) == fingerprint)
            return item.libraryPath;
    }
    return QString();
}

QString MediaLibrary::findExistingMedia(const QString& sourcePath, MediaType type) const
{
    const qint64 size = QFileInfo(sourcePath).size();
    for (const MediaItem& item : m_items) {
        if (item.type == type && item.fileSize == size && sameContent(sourcePath, item.libraryPath))
            return item.libraryPath;
    }
    return QString();
}

QString MediaLibrary::addMedia(const QString& sourcePath, MediaType type)
{
    QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists()) {
        qWarning() << "Source file does not exist:" << sourcePath;
        return QString();
    }

    // Check if already in library
    QString existing = findExistingMedia(sourcePath, type);
    if (!existing.isEmpty()) {
        qDebug() << "Media already in library:" << existing;
        return existing;
    }

    // Generate unique filename and copy
    QString targetPath = generateUniqueFilename(sourceInfo.fileName(), type);

    if (!QFile::copy(sourcePath, targetPath)) {
        qWarning() << "Failed to copy media to library:" << sourcePath << "->" << targetPath;
        return QString();
    }

    // The copy of a write-protected file is write-protected, too, and then
    // couldn't be deleted from the library
    QFile::setPermissions(targetPath, QFile::permissions(targetPath) | QFile::WriteOwner | QFile::WriteUser);

    // Create media item
    MediaItem item;
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.filename = sourceInfo.fileName();
    item.libraryPath = targetPath;
    item.type = type;
    item.dateAdded = QDateTime::currentDateTime();
    item.fileSize = sourceInfo.size();

    m_items.append(item);
    saveIndex();

    qDebug() << "Added media to library:" << item.filename << "->" << targetPath;
    emit mediaAdded(item);

    return targetPath;
}

QString MediaLibrary::addImage(const QString& sourcePath)
{
    return addMedia(sourcePath, Image);
}

QString MediaLibrary::addVideo(const QString& sourcePath)
{
    return addMedia(sourcePath, Video);
}

QList<MediaLibrary::MediaItem> MediaLibrary::getImages() const
{
    QList<MediaItem> images;
    for (const MediaItem& item : m_items) {
        if (item.type == Image) {
            images.append(item);
        }
    }
    // Sort by date added, newest first
    std::sort(images.begin(), images.end(), [](const MediaItem& a, const MediaItem& b) {
        return a.dateAdded > b.dateAdded;
    });
    return images;
}

QList<MediaLibrary::MediaItem> MediaLibrary::getVideos() const
{
    QList<MediaItem> videos;
    for (const MediaItem& item : m_items) {
        if (item.type == Video) {
            videos.append(item);
        }
    }
    // Sort by date added, newest first
    std::sort(videos.begin(), videos.end(), [](const MediaItem& a, const MediaItem& b) {
        return a.dateAdded > b.dateAdded;
    });
    return videos;
}

MediaLibrary::MediaItem MediaLibrary::getMediaByPath(const QString& libraryPath) const
{
    for (const MediaItem& item : m_items) {
        if (item.libraryPath == libraryPath) {
            return item;
        }
    }
    return MediaItem();  // Return empty item if not found
}

bool MediaLibrary::removeMedia(const QString& libraryPath)
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items[i].libraryPath == libraryPath) {
            // Remove the file, unless somebody else already did
            if (!QFile::exists(libraryPath) || QFile::remove(libraryPath)) {
                m_items.removeAt(i);
                saveIndex();
                emit mediaRemoved(libraryPath);
                qDebug() << "Removed media from library:" << libraryPath;
                return true;
            } else {
                qWarning() << "Failed to remove media file:" << libraryPath;
                return false;
            }
        }
    }
    return false;  // Not found
}

} // namespace Clarity
