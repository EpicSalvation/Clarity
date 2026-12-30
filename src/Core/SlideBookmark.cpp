// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SlideBookmark.h"

namespace Clarity {

namespace {

bool sameText(const Slide& a, const Slide& b)
{
    return a.text() == b.text() && a.richText() == b.richText() && a.textZones() == b.textZones();
}

/// The background counts too: imported PowerPoint slides are images without text
bool sameContent(const Slide& a, const Slide& b)
{
    // Copies of a slide share their image. Comparing the addresses first avoids
    // reading through megabytes of image data for every slide.
    const QByteArray imageA = a.backgroundImageData();
    const QByteArray imageB = b.backgroundImageData();
    return sameText(a, b) && a.backgroundType() == b.backgroundType()
        && a.backgroundColor() == b.backgroundColor()
        && a.backgroundVideoPath() == b.backgroundVideoPath()
        && (imageA.constData() == imageB.constData() || imageA == imageB);
}

} // namespace

int followSlide(const QList<Slide>& before, const QList<Slide>& after, int index)
{
    if (index < 0 || index >= before.count())
        return -1;

    // Every command changes one place in the list. What is the same at the
    // start and at the end narrows that place down; a slide outside it only
    // shifts. This also gets repeated slides right, such as a chorus.
    const int shorter = qMin(before.count(), after.count());
    int start = 0;
    while (start < shorter && sameContent(before[start], after[start]))
        ++start;
    int end = 0;
    while (end < shorter - start
           && sameContent(before[before.count() - 1 - end], after[after.count() - 1 - end]))
        ++end;

    if (index < start)
        return index;
    if (index >= before.count() - end)
        return index + after.count() - before.count();

    // It is inside. Look for the same slide, then for the same text in case it
    // was restyled as well. The nearest one wins.
    const int afterEnd = after.count() - end;
    for (const auto& same : {sameContent, sameText}) {
        int nearest = -1;
        for (int i = start; i < afterEnd; ++i) {
            if (same(before[index], after[i])
                && (nearest < 0 || qAbs(i - index) < qAbs(nearest - index)))
                nearest = i;
        }
        if (nearest >= 0)
            return nearest;
    }

    if (start >= afterEnd)
        return -1;                       // only removed: nothing is in its place
    return qMin(index, afterEnd - 1);    // edited: whatever is there now
}

} // namespace Clarity
