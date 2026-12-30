// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "Slide.h"
#include <QList>

namespace Clarity {

class PresentationItem;

/**
 * @brief Remembers a slide in a presentation that keeps changing.
 *
 * WHY: a slide number stops being right as soon as something is inserted,
 * moved or deleted before it. When the number of the live slide was wrong, the
 * audience saw a different slide. Slides have no ID, because those of songs and
 * scripture are generated again after every change. So this keeps the item, and
 * what its slides looked like, to find the slide again afterwards.
 *
 * Presentation owns these and keeps them up to date.
 */
struct SlideBookmark {
    PresentationItem* item = nullptr;   ///< nullptr: no slide, or the copyright slide
    int slideInItem = 0;
    QList<Slide> slides;                ///< The item's slides when last looked at (shared, not copied)
    bool copyrightSlide = false;        ///< The generated one at the end, which has no item
};

/**
 * @brief Where a slide went when a list of slides changed.
 * @return Its new index, or -1 if it is gone and nothing took its place
 */
int followSlide(const QList<Slide>& before, const QList<Slide>& after, int index);

} // namespace Clarity
