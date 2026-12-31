// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SongUsageTracker.h"

namespace Clarity {

bool SongUsageTracker::update(int songId, const QDateTime& lastUse, const QDateTime& now)
{
    // Nothing to read. Keep the seconds: a short blackout in the middle of a
    // song doesn't make it a new one.
    if (songId <= 0)
        return false;

    if (songId != m_songId) {
        m_songId = songId;
        m_seconds = 0;
    }
    if (m_seconds < SECONDS_TO_COUNT && ++m_seconds < SECONDS_TO_COUNT)
        return false;

    // A time in the future means that the clock was wrong back then. It must
    // not keep the song from being counted until that time comes.
    const auto inThisService = [&now](const QDateTime& time) {
        const qint64 ago = time.isValid() ? time.secsTo(now) : -1;
        return ago >= 0 && ago < SECONDS_BETWEEN_SERVICES;
    };
    // Measured from when the song was last seen, not from when it counted: it
    // may have been on screen for a long time since.
    const QDateTime lastSeen = m_lastSeen.value(songId);
    m_lastSeen[songId] = now;
    return !inThisService(lastSeen) && !inThisService(lastUse);
}

} // namespace Clarity
