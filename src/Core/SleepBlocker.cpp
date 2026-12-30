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
#endif

    m_active = active;
}

} // namespace Clarity
