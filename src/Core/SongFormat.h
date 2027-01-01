// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Slide.h"
#include <QString>

namespace Clarity {

/**
 * @brief How songs are turned into slides, as chosen in the settings
 */
struct SongFormat {
    static constexpr int MIN_FONT_SIZE = 12;
    static constexpr int MAX_FONT_SIZE = 144;
    static constexpr int MAX_LINES = 20;

    QString fontFamily;                 ///< Empty: the one used in the presentation
    int fontSize = DEFAULT_FONT_SIZE;   ///< On a 1080p screen, as everywhere
    int maxLines = 4;                   ///< Per slide, 0 = no limit
    bool sectionLabels = false;
    bool titleSlide = true;

    bool operator==(const SongFormat& other) const
    {
        return fontFamily == other.fontFamily && fontSize == other.fontSize && maxLines == other.maxLines
            && sectionLabels == other.sectionLabels && titleSlide == other.titleSlide;
    }
};

} // namespace Clarity
