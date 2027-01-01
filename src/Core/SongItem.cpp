// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "SongItem.h"
#include "SettingsManager.h"
#include <QJsonArray>

namespace Clarity {

SongItem::SongItem(QObject* parent)
    : PresentationItem(parent)
    , m_songId(-1)
    , m_songLibrary(nullptr)
    , m_settingsManager(nullptr)
    , m_includeTitleSlide(true)
    , m_includeSectionLabels(false)
    , m_maxLinesPerSlide(0)
    , m_hasCustomSectionOrder(false)
{
}

SongItem::SongItem(int songId, SongLibrary* library, QObject* parent)
    : PresentationItem(parent)
    , m_songId(songId)
    , m_songLibrary(library)
    , m_settingsManager(nullptr)
    , m_includeTitleSlide(true)
    , m_includeSectionLabels(false)
    , m_maxLinesPerSlide(0)
    , m_hasCustomSectionOrder(false)
{
    if (m_songLibrary) {
        connect(m_songLibrary, &SongLibrary::songUpdated,
                this, &SongItem::onSongUpdated);
        connect(m_songLibrary, &SongLibrary::songRemoved,
                this, &SongItem::onSongRemoved);
        refreshCopy();
    }
}

QString SongItem::displayName() const
{
    Song s = song();
    if (s.title().isEmpty()) {
        return tr("Song (not found)");
    }

    return s.title();
}

QString SongItem::displaySubtitle() const
{
    const Song s = song();
    QStringList lines;
    if (!s.author().isEmpty())
        lines << tr("by %1").arg(s.author());
    // Explains why editing a song of that name in the library changes nothing
    if (!s.title().isEmpty() && !isInLibrary())
        lines << tr("Saved in this presentation, not in your song library");
    return lines.join('\n');
}

QList<Slide> SongItem::generateSlides() const
{
    Song s = song();
    if (s.title().isEmpty()) {
        Slide errorSlide(tr("Song not found (ID: %1)").arg(m_songId));
        return QList<Slide>() << errorSlide;
    }

    SlideStyle style;
    if (m_hasCustomStyle) {
        style = m_itemStyle;
    }

    QList<Slide> slides;

    // Add title slide if requested
    if (m_includeTitleSlide && !s.title().isEmpty()) {
        Slide titleSlide;
        QString titleText = s.title();

        // Append CCLI info if enabled and song has a CCLI number
        if (m_settingsManager && m_settingsManager->showCcliOnTitleSlides()
            && !s.ccliNumber().isEmpty()) {
            QString ccliLine = tr("CCLI Song #%1").arg(s.ccliNumber());
            QString licenseNum = m_settingsManager->ccliLicenseNumber();
            if (!licenseNum.isEmpty()) {
                ccliLine += tr(" | CCLI License #%1").arg(licenseNum);
            }
            titleText += "\n" + ccliLine;
        }

        titleSlide.setText(titleText);
        style.applyTo(titleSlide);
        // Title slide: groupIndex = -1, groupLabel = empty (defaults)
        slides.append(titleSlide);
    }

    // Generate slides in section order
    QList<int> order = sectionOrder();
    for (int orderPos = 0; orderPos < order.count(); ++orderPos) {
        int sectionIdx = order[orderPos];
        QList<Slide> sectionSlides = s.sectionToSlides(sectionIdx, style, m_includeSectionLabels,
                                                       m_maxLinesPerSlide, m_splitEvenly);
        // Override groupIndex to reflect the order position (not the source section index)
        for (Slide& slide : sectionSlides) {
            slide.setGroupIndex(orderPos);
        }
        slides.append(sectionSlides);
    }

    // Cascading backgrounds: song slides don't have explicit backgrounds by default.
    // If the item has a custom style, the first slide is explicit (it's the user's choice).
    for (int i = 0; i < slides.count(); ++i) {
        slides[i].setHasExplicitBackground(m_hasCustomStyle && i == 0);
    }

    return slides;
}

void SongItem::setSongId(int songId)
{
    if (m_songId != songId) {
        m_songId = songId;
        refreshCopy();
        invalidateSlideCache();
        emit itemChanged();
    }
}

void SongItem::setSongLibrary(SongLibrary* library)
{
    if (m_songLibrary != library) {
        // Disconnect from old library
        if (m_songLibrary) {
            disconnect(m_songLibrary, nullptr, this, nullptr);
        }

        m_songLibrary = library;

        // Connect to new library
        if (m_songLibrary) {
            connect(m_songLibrary, &SongLibrary::songUpdated,
                    this, &SongItem::onSongUpdated);
            connect(m_songLibrary, &SongLibrary::songRemoved,
                    this, &SongItem::onSongRemoved);
            refreshCopy();
        }

        invalidateSlideCache();
        emit itemChanged();
    }
}

bool SongItem::songExists() const
{
    return !song().title().isEmpty();
}

bool SongItem::isInLibrary() const
{
    return m_songLibrary && m_songLibrary->indexOf(m_songId) >= 0;
}

void SongItem::refreshCopy()
{
    if (!isInLibrary())
        return;
    m_copy = m_songLibrary->getSong(m_songId);
    // Belongs to the library, and would grow the file
    m_copy.clearUsageHistory();
    m_copy.setLastUsed(QDateTime());
}

void SongItem::validateSectionOrder()
{
    if (!songExists())
        return;   // nothing to compare with
    const int count = song().sectionCount();
    for (int section : std::as_const(m_sectionOrder)) {
        if (section < 0 || section >= count) {
            m_sectionOrder.clear();
            m_hasCustomSectionOrder = false;
            return;
        }
    }
}

Song SongItem::song() const
{
    return isInLibrary() ? m_songLibrary->getSong(m_songId) : m_copy;
}

void SongItem::setIncludeTitleSlide(bool include)
{
    if (m_includeTitleSlide != include) {
        m_includeTitleSlide = include;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void SongItem::setIncludeSectionLabels(bool include)
{
    if (m_includeSectionLabels != include) {
        m_includeSectionLabels = include;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void SongItem::setSettingsManager(SettingsManager* settings)
{
    m_settingsManager = settings;
    invalidateSlideCache();
}

void SongItem::setMaxLinesPerSlide(int maxLines)
{
    if (m_maxLinesPerSlide != maxLines || !m_splitEvenly) {
        m_maxLinesPerSlide = maxLines;
        m_splitEvenly = true;
        invalidateSlideCache();
        emit itemChanged();
    }
}

QList<int> SongItem::sectionOrder() const
{
    if (m_hasCustomSectionOrder && !m_sectionOrder.isEmpty()) {
        return m_sectionOrder;
    }
    // Natural order: [0, 1, 2, ..., N-1]
    Song s = song();
    QList<int> order;
    for (int i = 0; i < s.sectionCount(); ++i) {
        order.append(i);
    }
    return order;
}

int SongItem::sectionCount() const
{
    return sectionOrder().count();
}

int SongItem::sectionOrderIndexForSlide(int slideInItem) const
{
    // Account for title slide offset
    int slideOffset = slideInItem;
    if (m_includeTitleSlide) {
        if (slideInItem == 0) {
            return -1;  // Title slide has no section
        }
        slideOffset = slideInItem - 1;
    }

    // Walk through sections to find which one this slide belongs to
    Song s = song();
    if (s.title().isEmpty()) return -1;

    SlideStyle style;
    if (m_hasCustomStyle) {
        style = m_itemStyle;
    }

    QList<int> order = sectionOrder();
    int slidesSoFar = 0;
    for (int orderPos = 0; orderPos < order.count(); ++orderPos) {
        int sectionIdx = order[orderPos];
        QList<Slide> sectionSlides = s.sectionToSlides(sectionIdx, style, m_includeSectionLabels,
                                                       m_maxLinesPerSlide, m_splitEvenly);
        slidesSoFar += sectionSlides.count();
        if (slideOffset < slidesSoFar) {
            return orderPos;
        }
    }

    return -1;
}

QString SongItem::sectionLabelAt(int orderIndex) const
{
    QList<int> order = sectionOrder();
    if (orderIndex < 0 || orderIndex >= order.count()) {
        return QString();
    }

    Song s = song();
    int sectionIdx = order[orderIndex];
    if (sectionIdx < 0 || sectionIdx >= s.sectionCount()) {
        return QString();
    }

    return s.sections()[sectionIdx].label;
}

namespace {
/// [0, 1, ..., count - 1]
QList<int> allPositions(int count)
{
    QList<int> positions;
    for (int i = 0; i < count; ++i)
        positions << i;
    return positions;
}
} // namespace

void SongItem::rearrangeSections(const QList<int>& positions)
{
    // Slides by section; a section can take several slides (max lines per
    // slide), and the title slide belongs to none
    const QList<Slide> slides = cachedSlides();
    QList<int> newSlides;
    QMap<int, QList<int>> slidesBySection;
    for (int i = 0; i < slides.count(); ++i) {
        if (slides[i].groupIndex() < 0)
            newSlides << i;
        else
            slidesBySection[slides[i].groupIndex()] << i;
    }

    const QList<int> order = sectionOrder();
    QList<int> newOrder;
    for (int position : positions) {
        newOrder << order[position];
        newSlides << slidesBySection.value(position);
    }

    rearrangeSlideEdits(newSlides);
    m_sectionOrder = newOrder;
    m_hasCustomSectionOrder = true;
    invalidateSlideCache();
    emit itemChanged();
}

void SongItem::moveSongSection(int from, int to)
{
    QList<int> positions = allPositions(sectionCount());
    if (from < 0 || from >= positions.count() || to < 0 || to >= positions.count() || from == to) {
        return;
    }
    positions.move(from, to);
    rearrangeSections(positions);
}

void SongItem::duplicateSongSection(int orderIndex)
{
    QList<int> positions = allPositions(sectionCount());
    if (orderIndex < 0 || orderIndex >= positions.count()) {
        return;
    }
    positions.insert(orderIndex + 1, orderIndex);
    rearrangeSections(positions);
}

bool SongItem::removeSongSection(int orderIndex)
{
    QList<int> positions = allPositions(sectionCount());
    if (positions.count() <= 1 || orderIndex < 0 || orderIndex >= positions.count()) {
        return false;
    }
    positions.removeAt(orderIndex);
    rearrangeSections(positions);
    return true;
}

bool SongItem::removeSlide(int slideInItem)
{
    const int section = sectionOrderIndexForSlide(slideInItem);
    if (section >= 0)
        return removeSongSection(section);
    if (!m_includeTitleSlide || slideInItem != 0 || sectionCount() == 0)
        return false;
    setIncludeTitleSlide(false);
    return true;
}

QJsonObject SongItem::toJson() const
{
    QJsonObject json = baseToJson();
    json["songId"] = m_songId;
    if (!m_copy.title().isEmpty()) {
        QJsonObject copy = m_copy.toJson();
        copy.remove("id");   // means nothing outside the library
        copy.remove("addedDate");
        json["song"] = copy;
    }
    json["includeTitleSlide"] = m_includeTitleSlide;
    json["includeSectionLabels"] = m_includeSectionLabels;
    json["maxLinesPerSlide"] = m_maxLinesPerSlide;
    json["splitEvenly"] = m_splitEvenly;

    if (m_hasCustomSectionOrder && !m_sectionOrder.isEmpty()) {
        QJsonArray orderArray;
        for (int idx : m_sectionOrder) {
            orderArray.append(idx);
        }
        json["sectionOrder"] = orderArray;
    }

    return json;
}

SongItem* SongItem::fromJson(const QJsonObject& json, SongLibrary* library, SettingsManager* settings)
{
    if (json["type"].toString() != "song") {
        qWarning("SongItem::fromJson: type mismatch");
        return nullptr;
    }

    SongItem* item = new SongItem();
    item->applyBaseJson(json);
    item->m_copy = Song::fromJson(json["song"].toObject());
    // Files of older versions have no copy. All there is then is the number,
    // which is only right on the computer where the file was made.
    if (item->m_copy.title().isEmpty())
        item->m_songId = json["songId"].toInt(-1);
    else
        item->m_songId = library ? library->findSaved(item->m_copy) : -1;
    item->m_includeTitleSlide = json["includeTitleSlide"].toBool(true);
    item->m_includeSectionLabels = json["includeSectionLabels"].toBool(false);
    item->m_maxLinesPerSlide = json["maxLinesPerSlide"].toInt(0);
    // Files of older versions must keep their slides
    item->m_splitEvenly = json["splitEvenly"].toBool(false);
    item->m_settingsManager = settings;

    // Restore custom section order
    if (json.contains("sectionOrder")) {
        QJsonArray orderArray = json["sectionOrder"].toArray();
        for (const QJsonValue& val : orderArray) {
            item->m_sectionOrder.append(val.toInt());
        }
        item->m_hasCustomSectionOrder = !item->m_sectionOrder.isEmpty();
    }

    // Set library (which also connects signals)
    item->setSongLibrary(library);
    item->validateSectionOrder();

    return item;
}

void SongItem::onSongUpdated(int id)
{
    if (id == m_songId) {
        refreshCopy();
        validateSectionOrder();
        invalidateSlideCache();
        emit itemChanged();
    }
}

void SongItem::onSongRemoved(int id)
{
    if (id == m_songId) {
        // From now on the copy is shown
        invalidateSlideCache();
        emit itemChanged();
    }
}

} // namespace Clarity
