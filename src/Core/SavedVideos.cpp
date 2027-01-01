// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SavedVideos.h"
#include "MediaLibrary.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QMap>
#include <functional>

namespace Clarity {
namespace {

const QLatin1String VIDEOS("videos");

/// Calls @p change with every video path anywhere inside @p value
void forEachPath(QJsonValue& value, const std::function<QString(const QString&)>& change)
{
    if (value.isArray()) {
        QJsonArray array = value.toArray();
        for (int i = 0; i < array.size(); ++i) {
            QJsonValue element = array[i];
            forEachPath(element, change);
            array[i] = element;
        }
        value = array;
    } else if (value.isObject()) {
        QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            QJsonValue element = it.value();
            if (it.key() == QLatin1String("backgroundVideoPath") && !element.toString().isEmpty())
                element = change(element.toString());
            else
                forEachPath(element, change);
            it.value() = element;
        }
        value = object;
    }
}

bool isFile(const QString& path)
{
    return QFileInfo(path).isFile();
}

/// Looks for "E:/Easter/videos/sky.mp4" as videos/sky.mp4 and sky.mp4 in the
/// folder of the .cly, so that a whole folder can be moved to another drive.
QString findNextToFile(const QString& path, const QString& folder)
{
    if (folder.isEmpty())
        return {};
    // The path may come from Windows even if this computer doesn't run it
    QStringList parts = QString(path).replace('\\', '/').split('/', Qt::SkipEmptyParts);
    parts.removeAll("..");
    for (; !parts.isEmpty(); parts.removeFirst()) {
        const QString candidate = folder + '/' + parts.join('/');
        if (isFile(candidate))
            return candidate;
    }
    return {};
}

QString find(const QString& path, const QString& fingerprint, const QString& folder,
             const MediaLibrary& library)
{
    if (!fingerprint.isEmpty()) {
        if (MediaLibrary::fingerprint(path) == fingerprint)
            return path;
        const QString inLibrary = library.findByFingerprint(fingerprint);
        if (!inLibrary.isEmpty())
            return inLibrary;
    } else if (isFile(path)) {
        return path;   // saved by an older version: nothing to compare with
    }

    const QString nextToFile = findNextToFile(path, folder);
    if (!nextToFile.isEmpty())
        return nextToFile;
    // The same name with other content: most likely the video was replaced
    return isFile(path) ? path : QString();
}

} // namespace

void SavedVideos::addFingerprints(QJsonObject& presentation, const QJsonObject& known)
{
    QJsonObject videos;
    QJsonValue root = presentation;
    forEachPath(root, [&](const QString& path) {
        if (!videos.contains(path)) {
            const QString fingerprint = MediaLibrary::fingerprint(path);
            if (!fingerprint.isEmpty())
                videos[path] = fingerprint;
            else if (known.contains(path))
                videos[path] = known[path];
        }
        return path;
    });
    if (!videos.isEmpty())
        presentation[VIDEOS] = videos;
}

bool SavedVideos::isUsed(const QJsonObject& presentation, const QString& path)
{
    bool used = false;
    QJsonValue root = presentation;
    forEachPath(root, [&](const QString& other) {
        used = used || QDir::cleanPath(other) == QDir::cleanPath(path);
        return other;
    });
    return used;
}

QStringList SavedVideos::locate(QJsonObject& presentation, const QString& folder,
                                const MediaLibrary& library)
{
    const QJsonObject videos = presentation[VIDEOS].toObject();
    presentation.remove(VIDEOS);   // so that it isn't searched for paths

    QMap<QString, QString> located;   // many slides can share a video
    QJsonObject locatedVideos;
    QStringList missing;
    QJsonValue root = presentation;
    forEachPath(root, [&](const QString& path) {
        if (!located.contains(path)) {
            const QString found = find(path, videos[path].toString(), folder, library);
            if (found.isEmpty()) {
                qWarning() << "Video not found:" << path;
                missing << path;
            }
            located[path] = found.isEmpty() ? path : found;
            if (videos.contains(path))
                locatedVideos[located[path]] = videos[path];
        }
        return located[path];
    });
    presentation = root.toObject();
    if (!locatedVideos.isEmpty())
        presentation[VIDEOS] = locatedVideos;
    return missing;
}

} // namespace Clarity
