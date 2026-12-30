// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

namespace Clarity {

/**
 * @brief Keeps the computer and its screens awake while the audience is watching
 *
 * WHY THIS EXISTS: Windows and macOS count keyboard and mouse input, not slides. During
 * a long sermon nobody touches the computer, so it would turn off the projector
 * or go to sleep in the middle of the service.
 *
 * NECESSARY EXCEPTION: Qt has no way to do this, so SleepBlocker.cpp calls the
 * Windows and macOS APIs directly, which the project otherwise avoids. Keep
 * those calls confined to that file. On Linux this class does nothing.
 *
 * LIMITS: The computer still sleeps when someone chooses Sleep or closes the lid,
 * and a classic Windows screen saver, if one is turned on, may still start.
 */
class SleepBlocker {
public:
    SleepBlocker() = default;
    ~SleepBlocker() { setActive(false); }
    SleepBlocker(const SleepBlocker&) = delete;
    SleepBlocker& operator=(const SleepBlocker&) = delete;

    /**
     * @brief Start or stop keeping the computer awake
     *
     * Always call from the same thread: Windows ties the request to the calling
     * thread. Both systems drop the request by themselves if the process crashes.
     */
    void setActive(bool active);

    /// Whether staying awake is currently requested
    bool isActive() const { return m_active; }

private:
    bool m_active = false;
#ifdef __APPLE__
    // macOS's handle for the request, needed to end it (an IOPMAssertionID;
    // written out so that this header doesn't pull in Apple's)
    unsigned int m_assertionId = 0;
#endif
};

} // namespace Clarity
