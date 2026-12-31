// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SleepBlocker.h"
#include <QDebug>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <IOKit/pwr_mgt/IOPMLib.h>
#endif

namespace Clarity {

void SleepBlocker::setActive(bool active)
{
    if (active == m_active)
        return;

#ifdef Q_OS_WIN
    // ES_CONTINUOUS makes the request last until the next call, instead of only
    // resetting the idle timer once. On its own, it cancels the request.
    const EXECUTION_STATE request = active
        ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED
        : ES_CONTINUOUS;
    if (SetThreadExecutionState(request) == 0) {
        // m_active stays as it was, so the next status change tries again
        qWarning() << "SleepBlocker: Windows refused to" << (active ? "block" : "allow") << "sleep";
        return;
    }
    qDebug() << "SleepBlocker: Sleep" << (active ? "blocked" : "allowed");
#elif defined(Q_OS_MACOS)
    // An "assertion" is macOS's name for a request to stay awake. This type
    // keeps the display on, and macOS never idle-sleeps with the display on.
    // The text is what users see in Activity Monitor and "pmset -g assertions".
    const IOReturn result = active
        ? IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep,
                                      kIOPMAssertionLevelOn,
                                      CFSTR("Clarity is showing slides"),
                                      &m_assertionId)
        : IOPMAssertionRelease(m_assertionId);
    if (result != kIOReturnSuccess) {
        // m_active stays as it was, so the next status change tries again
        qWarning() << "SleepBlocker: macOS refused to" << (active ? "block" : "allow")
                   << "sleep, error" << result;
        return;
    }
    qDebug() << "SleepBlocker: Sleep" << (active ? "blocked" : "allowed");
#endif

    m_active = active;
}

} // namespace Clarity
