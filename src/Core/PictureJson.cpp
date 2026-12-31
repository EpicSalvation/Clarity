// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "PictureJson.h"

#include <QDebug>

namespace Clarity {

namespace {
// Per thread, so that a file written in the background can't end up with
// references in it
thread_local SharedPictures* t_shared = nullptr;

// Base64 has no colon, so a reference can't be mistaken for a picture
const QLatin1String REFERENCE("shared:");
}

PictureJson::Sharing::Sharing(SharedPictures& pictures)
    : m_previous(t_shared)
{
    t_shared = &pictures;
}

PictureJson::Sharing::~Sharing()
{
    t_shared = m_previous;
}

QString PictureJson::write(const QByteArray& picture)
{
    if (!t_shared || picture.isEmpty())
        return QString::fromLatin1(picture.toBase64());

    // The address identifies the picture without looking at its bytes. It can't
    // come to mean another one: as long as the picture is in the list, its
    // memory isn't freed, and whoever changes it gets a copy elsewhere. The
    // size is there because a part of a picture can start at the same address.
    const QString reference = REFERENCE + QString::number(quintptr(picture.constData()), 16)
        + '/' + QString::number(picture.size());
    t_shared->insert(reference, picture);
    return reference;
}

QByteArray PictureJson::read(const QString& text)
{
    if (!text.startsWith(REFERENCE))
        return QByteArray::fromBase64(text.toLatin1());

    if (!t_shared || !t_shared->contains(text)) {
        qCritical() << "A picture is missing:" << text;
        return {};
    }
    return t_shared->value(text);
}

} // namespace Clarity
