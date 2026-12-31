// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace Clarity {

/// Pictures that a JSON object refers to instead of containing them
using SharedPictures = QHash<QString, QByteArray>;

/**
 * How a presentation's pictures are written to JSON and read back. Everything
 * in a presentation that has a picture must use these two functions.
 *
 * Normally that is Base64 text, for files and for the displays.
 */
namespace PictureJson {

QString write(const QByteArray& picture);
QByteArray read(const QString& text);

/**
 * While this exists, pictures are not converted but shared.
 *
 * WHY THIS EXISTS: undo keeps the last 50 states of the presentation as JSON.
 * With every picture in each of them, 30 picture slides took gigabytes, and
 * each edit had to wait for the conversion.
 *
 * HOW IT WORKS: write() puts the picture into @p pictures and returns a short
 * reference to it. A QByteArray is only copied when it is changed, so however
 * many states have a picture, it is in memory once.
 *
 * This is a hidden setting, which is normally best avoided. The alternative was
 * another parameter for every toJson() and fromJson() between the presentation
 * and its slides, a dozen classes that have nothing to do with undo.
 *
 * Such JSON means nothing without @p pictures: never save or send it.
 */
class Sharing {
public:
    explicit Sharing(SharedPictures& pictures);
    ~Sharing();
    Sharing(const Sharing&) = delete;
    Sharing& operator=(const Sharing&) = delete;

private:
    SharedPictures* m_previous;
};

} // namespace PictureJson
} // namespace Clarity
