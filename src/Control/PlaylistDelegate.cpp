// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "PlaylistDelegate.h"
#include "AppStyle.h"
#include "Core/ItemListModel.h"

#include <QCoreApplication>
#include <QPainter>

namespace Clarity {

static QFont badgeFont(QFont font, int height)
{
    font.setBold(true);
    font.setPixelSize(height * 2 / 3);
    return font;
}

static int badgeWidth(const QFont& font, int height)
{
    return QFontMetrics(badgeFont(font, height))
               .horizontalAdvance(QCoreApplication::translate("PlaylistDelegate", "LIVE")) + height * 2 / 3;
}

QRect drawLiveBadge(QPainter* painter, const QRect& rect, int height)
{
    const QString text = QCoreApplication::translate("PlaylistDelegate", "LIVE");
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const int width = badgeWidth(painter->font(), height);
    painter->setFont(badgeFont(painter->font(), height));

    const QRect badge(rect.right() - width - 3, rect.top() + 4, width, height);
    painter->setPen(Qt::NoPen);
    painter->setBrush(LIVE_COLOR);
    painter->drawRoundedRect(badge, 3, 3);
    painter->setPen(Qt::white);
    painter->drawText(badge, Qt::AlignCenter, text);
    painter->restore();
    return badge;
}

static constexpr int ENTRY_HEIGHT = 34;
static constexpr int ICON_SIZE = 18;
static constexpr int BADGE_HEIGHT = 18;

PlaylistDelegate::PlaylistDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
    , m_songIcon(AppStyle::themedIcon(":/icons/toolbar-song.svg"))
    , m_scriptureIcon(AppStyle::themedIcon(":/icons/toolbar-scripture.svg"))
    , m_slideIcon(AppStyle::themedIcon(":/icons/toolbar-slide-blank.svg"))
    , m_groupIcon(AppStyle::themedIcon(":/icons/toolbar-slide-group.svg"))
{
}

void PlaylistDelegate::initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const
{
    QStyledItemDelegate::initStyleOption(option, index);
    switch (index.data(ItemListModel::ItemTypeRole).toInt()) {
    case PresentationItem::SongItemType: option->icon = m_songIcon; break;
    case PresentationItem::CustomSlideItemType: option->icon = m_slideIcon; break;
    case PresentationItem::SlideGroupItemType: option->icon = m_groupIcon; break;
    default: option->icon = m_scriptureIcon; break;
    }
    option->features |= QStyleOptionViewItem::HasDecoration;
    option->decorationSize = QSize(ICON_SIZE, ICON_SIZE);

    // Shortened here and not by the style, which doesn't know about the badge
    int space = option->rect.width() - ICON_SIZE - 28;
    if (hasBadge(index))
        space -= badgeWidth(option->font, BADGE_HEIGHT) + 4;
    option->text = option->fontMetrics.elidedText(option->text.simplified(), Qt::ElideRight, qMax(0, space));
}

QSize PlaylistDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const
{
    // No wider than the list, which gives every entry its own width
    return QSize(1, ENTRY_HEIGHT);
}

void PlaylistDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                             const QModelIndex& index) const
{
    QStyledItemDelegate::paint(painter, option, index);
    if (!hasBadge(index)) return;
    QRect area = option.rect;
    area.setTop(area.center().y() - BADGE_HEIGHT / 2 - 3);   // vertically centered
    drawLiveBadge(painter, area, BADGE_HEIGHT);
}

} // namespace Clarity
