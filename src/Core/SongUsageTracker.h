// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QDateTime>
#include <QHash>

namespace Clarity {

/**
 * Decides when showing a song counts as a use for the CCLI report.
 *
 * WHY THIS EXISTS: churches report these numbers for licensing. Counting every
 * song that was clicked made them too high: preparing counted, and so did
 * opening the presentation again. CCLI asks for one entry per service, with the
 * songs whose words were shown to the congregation.
 *
 * HOW IT WORKS: the control window says once per second which song can be read.
 * Asking regularly, instead of reacting to each event, means that no way of
 * hiding a slide (blackout, closed display, missing screen) can be forgotten.
 */
class SongUsageTracker {
public:
    /// Shorter is skipping past the song, or a wrong click corrected
    static constexpr int SECONDS_TO_COUNT = 10;

    /// Clarity doesn't know when a service ends. A song that returns within
    /// this time is a reprise, or Clarity was restarted. After it, it is the
    /// next service.
    static constexpr int SECONDS_BETWEEN_SERVICES = 60 * 60;

    /**
     * Call once per second.
     * @param songId   The song whose lyrics can be read now; 0 if none
     * @param lastUse  Its last recorded use, which may be from before a restart
     * @return true if a use must be recorded now
     */
    bool update(int songId, const QDateTime& lastUse, const QDateTime& now);

private:
    int m_songId = 0;    ///< The last one that could be read
    int m_seconds = 0;   ///< For how long
    QHash<int, QDateTime> m_lastSeen;   ///< Songs that counted, or would have
};

} // namespace Clarity
