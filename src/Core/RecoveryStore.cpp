// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "RecoveryStore.h"
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>

namespace Clarity {

namespace {

std::unique_ptr<QLockFile> makeLock(const QString& basePath)
{
    auto lock = std::make_unique<QLockFile>(basePath + ".lock");
    // By default a lock counts as abandoned after 30 seconds. Ours is held for
    // hours, so only the owner's death (checked separately by Qt) may free it.
    lock->setStaleLockTime(0);
    return lock;
}

} // namespace

RecoveryStore::RecoveryStore(const QString& directory)
    : m_directory(directory)
    , m_basePath(directory + '/' + QUuid::createUuid().toString(QUuid::WithoutBraces))
{
}

bool RecoveryStore::save(const QJsonObject& presentation, const QString& originalPath)
{
    if (!QDir().mkpath(m_directory)) {
        qWarning() << "Cannot create recovery folder:" << m_directory;
        return false;
    }

    // Lock before writing, so another Clarity never sees an unowned file
    if (!m_lock) {
        auto lock = makeLock(m_basePath);
        if (!lock->tryLock(0)) {
            qWarning() << "Cannot lock recovery file:" << m_basePath << lock->error();
            return false;
        }
        m_lock = std::move(lock);
    }

    QJsonObject root;
    root["originalPath"] = originalPath;
    root["savedAt"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    root["presentation"] = presentation;

    // Atomic, so crashing during an autosave leaves the previous copy intact
    QSaveFile file(m_basePath + ".json");
    if (!file.open(QIODevice::WriteOnly)
        || file.write(QJsonDocument(root).toJson(QJsonDocument::Compact)) == -1
        || !file.commit()) {
        qWarning() << "Cannot write recovery file:" << file.fileName() << file.errorString();
        return false;
    }
    return true;
}

void RecoveryStore::clear()
{
    QFile file(m_basePath + ".json");
    if (file.exists() && !file.remove())
        qWarning() << "Cannot remove recovery file:" << file.fileName() << file.errorString();

    m_lock.reset();   // also deletes the lock file
}

QList<RecoveredPresentation> RecoveryStore::findAbandoned() const
{
    QList<RecoveredPresentation> abandoned;

    const QFileInfoList files = QDir(m_directory).entryInfoList({"*.json"}, QDir::Files);
    for (const QFileInfo& info : files) {
        const QString basePath = info.path() + '/' + info.completeBaseName();

        // Getting the lock proves the owner is gone. For our own file this
        // fails as well, because m_lock holds it.
        if (!makeLock(basePath)->tryLock(0))
            continue;

        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Cannot open recovery file:" << info.filePath() << file.errorString();
            continue;
        }
        QJsonParseError error;
        const QJsonObject root = QJsonDocument::fromJson(file.readAll(), &error).object();
        if (error.error != QJsonParseError::NoError || !root["presentation"].isObject()) {
            // Left on disk: it may still be recoverable by hand
            qWarning() << "Recovery file is damaged:" << info.filePath() << error.errorString();
            continue;
        }

        RecoveredPresentation recovered;
        recovered.recoveryFile = info.filePath();
        recovered.originalPath = root["originalPath"].toString();
        recovered.savedAt = QDateTime::fromString(root["savedAt"].toString(), Qt::ISODate);
        recovered.presentation = root["presentation"].toObject();
        abandoned.append(recovered);
    }

    std::sort(abandoned.begin(), abandoned.end(),
              [](const RecoveredPresentation& a, const RecoveredPresentation& b) {
                  return a.savedAt > b.savedAt;
              });
    return abandoned;
}

bool RecoveryStore::discard(const RecoveredPresentation& recovered)
{
    QFile file(recovered.recoveryFile);
    if (!file.remove()) {
        qWarning() << "Cannot remove recovery file:" << file.fileName() << file.errorString();
        return false;
    }
    return true;
}

} // namespace Clarity
