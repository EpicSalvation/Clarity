// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "JsonLibraryFile.h"
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

namespace Clarity {

JsonLibraryFile::JsonLibraryFile(const QString& path, const QString& listKey)
    : m_path(path)
    , m_listKey(listKey)
{
}

bool JsonLibraryFile::load(QJsonObject& root)
{
    root = QJsonObject();
    m_preservedPath.clear();

    QFile file(m_path);
    if (!file.exists()) {
        qDebug() << "Library file doesn't exist yet, starting empty:" << m_path;
        m_status = Status::Ready;
        return true;
    }

    if (!file.open(QIODevice::ReadOnly)) {
        qCritical() << "Cannot open library file, saving is disabled to protect it:"
                    << m_path << file.errorString();
        m_status = Status::Unavailable;
        return false;
    }

    const QByteArray data = file.readAll();
    // readAll() returns whatever it got before a disk or network error, which
    // would look like damage. The file itself may be fine, so leave it alone.
    if (file.error() != QFileDevice::NoError) {
        qCritical() << "Cannot read library file, saving is disabled to protect it:"
                    << m_path << file.errorString();
        m_status = Status::Unavailable;
        return false;
    }
    file.close();   // Windows can't rename an open file

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError
        || !document.object().value(m_listKey).isArray()) {
        qCritical() << "Library file is damaged:" << m_path << parseError.errorString();
        m_status = setAsideDamagedFile() ? Status::SetAside : Status::Unavailable;
        return false;
    }

    root = document.object();
    m_status = Status::Ready;
    return true;
}

bool JsonLibraryFile::setAsideDamagedFile()
{
    // Renaming rather than copying: it can't half-finish, needs no disk space,
    // and stops the same damage from being reported again on the next launch.
    const QString base = m_path + ".damaged-"
        + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");

    // QFile::rename() never overwrites, so a second damaged file within the
    // same second just needs another name.
    QString target = base;
    for (int suffix = 2; QFile::exists(target); ++suffix)
        target = base + '-' + QString::number(suffix);

    QFile file(m_path);
    if (!file.rename(target)) {
        qCritical() << "Cannot set the damaged file aside, saving is disabled to protect it:"
                    << m_path << file.errorString();
        return false;
    }

    m_preservedPath = target;
    qWarning() << "Damaged library file kept as" << target;
    return true;
}

bool JsonLibraryFile::save(const QJsonObject& root)
{
    const bool neverRead = m_status == Status::NotLoaded && QFile::exists(m_path);
    if (m_status == Status::Unavailable || neverRead) {
        qWarning() << "Not saving over library file that hasn't been read:" << m_path;
        return false;
    }

    // First save on a new machine: the folder may not exist yet
    const QDir dir = QFileInfo(m_path).dir();
    if (!dir.exists() && !dir.mkpath(".")) {
        qCritical() << "Failed to create library directory:" << dir.path();
        return false;
    }

    // Atomic write: QSaveFile fills a temporary file and renames it into place
    // on commit, so a crash mid-save can't truncate the existing library.
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly)) {
        qCritical() << "Failed to save library file:" << m_path << file.errorString();
        return false;
    }

    const qint64 written = file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (written == -1 || !file.commit()) {
        qCritical() << "Failed to write library file:" << m_path << file.errorString();
        return false;
    }
    return true;
}

} // namespace Clarity
