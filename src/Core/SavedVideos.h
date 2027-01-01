// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QJsonObject>
#include <QStringList>

namespace Clarity {

class MediaLibrary;

/**
 * Finding the videos of a saved presentation again.
 *
 * WHY THIS EXISTS: images are stored inside the .cly file, but videos are far
 * too large for that, so the file only has their paths. On another computer
 * those lead nowhere, or, worse, to a different video of the same name.
 *
 * HOW IT WORKS: saving adds a "videos" object that maps each path to a
 * fingerprint of the video (see MediaLibrary::fingerprint()). Opening uses it
 * to recognize the video wherever it is on this computer.
 *
 * Both functions work on the JSON rather than on the presentation, because a
 * video can be the background of a slide, an item or a single slide's style.
 * In the JSON, all of these are called "backgroundVideoPath".
 */
namespace SavedVideos {

/// Adds "videos" to @p presentation. Videos that can't be read, because they
/// are missing on this computer, keep what @p known says about them.
void addFingerprints(QJsonObject& presentation, const QJsonObject& known);

/// Points every path in @p presentation to the video on this computer.
/// @param folder  Where the .cly file is; videos may be next to it. Can be empty.
/// @return the paths of the videos that weren't found
QStringList locate(QJsonObject& presentation, const QString& folder, const MediaLibrary& library);

/// Whether a video is the background of anything in @p presentation
bool isUsed(const QJsonObject& presentation, const QString& path);

} // namespace SavedVideos
} // namespace Clarity
