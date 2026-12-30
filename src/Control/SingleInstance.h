// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QString>
#include <QStringList>

namespace Clarity {

/**
 * Lets only one control window run at a time.
 *
 * WHY THIS EXISTS: double-clicking a .cly starts Clarity, even while it is
 * running. A second one would take the IPC connection from the first, so that
 * displays end up following the wrong window, and both would save the song
 * library over each other.
 *
 * HOW IT WORKS: a starting Clarity looks for one that is listening on the IPC
 * server, asks it to come to the front and open the file, and exits.
 */
namespace SingleInstance {

enum class Result {
    NotRunning,   ///< Start normally
    HandedOver,   ///< The other one has taken over; exit
    NoAnswer      ///< The other one hangs, or is a version that can't do this
};

/// The presentation named on the command line, as an absolute path. Empty if
/// there is none. Double-clicking a .cly passes it this way.
QString fileToOpen(const QStringList& arguments);

/// Blocks until the running Clarity answers.
/// @param filePath  Absolute path to open; empty to only bring it to the front
Result handOver(const QString& filePath, int timeoutMs = 5000);

} // namespace SingleInstance
} // namespace Clarity
