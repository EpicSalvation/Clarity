// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "EsvScriptureItem.h"
#include "SettingsManager.h"
#include "VerseReferences.h"
#include <QJsonArray>

namespace Clarity {

EsvScriptureItem::EsvScriptureItem(QObject* parent)
    : PresentationItem(parent)
    , m_settingsManager(nullptr)
    , m_oneVersePerSlide(true)
    , m_includeVerseNumbers(true)
    , m_includeVerseReferences(false)
    , m_includeHeaderSlide(true)
    , m_isPurged(false)
{
}

EsvScriptureItem::EsvScriptureItem(const EsvPassage& passage, QObject* parent)
    : PresentationItem(parent)
    , m_reference(passage.canonical)
    , m_verses(passage.verses)
    , m_copyright(passage.copyright)
    , m_settingsManager(nullptr)
    , m_oneVersePerSlide(true)
    , m_includeVerseNumbers(true)
    , m_includeVerseReferences(false)
    , m_includeHeaderSlide(true)
    , m_isPurged(false)
{
}

QString EsvScriptureItem::displayName() const
{
    if (m_reference.isEmpty()) {
        return tr("ESV Scripture");
    }
    return m_reference;
}

QString EsvScriptureItem::displaySubtitle() const
{
    if (m_isPurged) {
        return tr("ESV (purged)");
    }
    return QStringLiteral("ESV");
}

QList<Slide> EsvScriptureItem::generateSlides(bool oldReferences) const
{
    QList<Slide> slides;

    if (m_isPurged) {
        Slide placeholder(tr("[ESV content purged]\n%1").arg(m_reference));
        if (m_hasCustomStyle) {
            m_itemStyle.applyTo(placeholder);
        }
        slides.append(placeholder);
        return slides;
    }

    if (m_verses.isEmpty()) {
        Slide errorSlide(tr("No ESV scripture loaded for: %1").arg(m_reference));
        if (m_hasCustomStyle) {
            m_itemStyle.applyTo(errorSlide);
        }
        slides.append(errorSlide);
        return slides;
    }

    // Check scripture reference position setting
    bool refAtBottom = m_settingsManager
        && m_settingsManager->scriptureReferencePosition() == "bottom";

    // Helper to create and style a slide
    auto createSlide = [this](const QString& text) -> Slide {
        Slide slide(text);
        if (m_hasCustomStyle) {
            m_itemStyle.applyTo(slide);
        }
        return slide;
    };

    // Helper to create a scripture template slide with reference in its own zone
    auto createScriptureSlide = [&](const QString& refText, const QString& bodyText) -> Slide {
        Slide slide;
        if (m_hasCustomStyle) {
            m_itemStyle.applyTo(slide);
        }
        slide.setSlideTemplate(SlideTemplate::Scripture);
        auto zones = Slide::createTemplateZones(SlideTemplate::Scripture, refAtBottom);
        for (auto& zone : zones) {
            if (zone.id == "reference") {
                zone.text = refText;
                zone.textColor = slide.textColor();
                zone.fontFamily = slide.fontFamily();
            } else if (zone.id == "body") {
                zone.text = bodyText;
                zone.textColor = slide.textColor();
                zone.fontFamily = slide.fontFamily();
                zone.fontSize = slide.fontSize();
            }
        }
        slide.setTextZones(zones);
        return slide;
    };

    // Add header slide if requested
    if (m_includeHeaderSlide) {
        QString headerText = QStringLiteral("%1 (ESV)").arg(m_reference);
        slides.append(createSlide(headerText));
    }

    if (m_oneVersePerSlide) {
        QList<int> numbers;
        for (const EsvVerse& verse : m_verses)
            numbers << verse.number;
        const QStringList references = verseReferences(m_reference, numbers);

        // Each verse gets its own slide
        for (int i = 0; i < m_verses.count(); ++i) {
            const EsvVerse& verse = m_verses[i];
            QString bodyText;
            if (m_includeVerseNumbers) {
                bodyText = QStringLiteral("%1 %2").arg(verse.number).arg(verse.text);
            } else {
                bodyText = verse.text;
            }

            if (m_includeVerseReferences) {
                const QString reference = oldReferences
                    ? QStringLiteral("%1:%2").arg(m_reference).arg(verse.number) : references[i];
                QString refText = QStringLiteral("%1 (ESV)").arg(reference);
                slides.append(createScriptureSlide(refText, bodyText));
            } else {
                slides.append(createSlide(bodyText));
            }
        }
    } else {
        // All verses on one slide
        QStringList parts;
        for (const EsvVerse& verse : m_verses) {
            if (m_includeVerseNumbers) {
                parts.append(QStringLiteral("%1 %2").arg(verse.number).arg(verse.text));
            } else {
                parts.append(verse.text);
            }
        }
        QString combinedText = parts.join(" ");

        if (m_includeVerseReferences) {
            QString refText = QStringLiteral("%1 (ESV)").arg(m_reference);
            slides.append(createScriptureSlide(refText, combinedText));
        } else {
            slides.append(createSlide(combinedText));
        }
    }

    // Cascading backgrounds: ESV slides don't have explicit backgrounds by default.
    // If the item has a custom style, the first slide gets an explicit background.
    for (int i = 0; i < slides.count(); ++i) {
        slides[i].setHasExplicitBackground(m_hasCustomStyle && i == 0);
    }

    return slides;
}

void EsvScriptureItem::setReference(const QString& reference)
{
    if (m_reference != reference) {
        m_reference = reference;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void EsvScriptureItem::setVerses(const QList<EsvVerse>& verses)
{
    m_verses = verses;
    m_isPurged = false;
    invalidateSlideCache();
    emit itemChanged();
}

void EsvScriptureItem::setSettingsManager(SettingsManager* settings)
{
    m_settingsManager = settings;
}

void EsvScriptureItem::setOneVersePerSlide(bool onePerSlide)
{
    if (m_oneVersePerSlide != onePerSlide) {
        m_oneVersePerSlide = onePerSlide;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void EsvScriptureItem::setIncludeVerseNumbers(bool include)
{
    if (m_includeVerseNumbers != include) {
        m_includeVerseNumbers = include;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void EsvScriptureItem::setIncludeVerseReferences(bool include)
{
    if (m_includeVerseReferences != include) {
        m_includeVerseReferences = include;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void EsvScriptureItem::setIncludeHeaderSlide(bool include)
{
    if (m_includeHeaderSlide != include) {
        m_includeHeaderSlide = include;
        invalidateSlideCache();
        emit itemChanged();
    }
}

void EsvScriptureItem::purgeCache()
{
    m_verses.clear();
    m_isPurged = true;
    discardTextEdits();   // they contain the text, too
    emit itemChanged();
    qDebug() << "EsvScriptureItem: Purged cached content for" << m_reference;
}

QJsonObject EsvScriptureItem::toJson() const
{
    QJsonObject json = baseToJson();
    json["reference"] = m_reference;
    json["copyright"] = m_copyright;
    json["oneVersePerSlide"] = m_oneVersePerSlide;
    json["includeVerseNumbers"] = m_includeVerseNumbers;
    json["includeVerseReferences"] = m_includeVerseReferences;
    json["includeHeaderSlide"] = m_includeHeaderSlide;
    json["isPurged"] = m_isPurged;

    // Serialize cached verses (this is the ESV "cache" that must be purgeable)
    if (!m_isPurged) {
        QJsonArray versesArray;
        for (const EsvVerse& verse : m_verses) {
            QJsonObject verseJson;
            verseJson["number"] = verse.number;
            verseJson["text"] = verse.text;
            versesArray.append(verseJson);
        }
        json["verses"] = versesArray;
    }

    return json;
}

EsvScriptureItem* EsvScriptureItem::fromJson(const QJsonObject& json, SettingsManager* settings)
{
    if (json["type"].toString() != "esvScripture") {
        qWarning("EsvScriptureItem::fromJson: type mismatch");
        return nullptr;
    }

    EsvScriptureItem* item = new EsvScriptureItem();
    item->applyBaseJson(json);
    item->m_settingsManager = settings;
    item->m_reference = json["reference"].toString();
    item->m_copyright = json["copyright"].toString();
    item->m_oneVersePerSlide = json["oneVersePerSlide"].toBool(true);
    item->m_includeVerseNumbers = json["includeVerseNumbers"].toBool(true);
    item->m_includeVerseReferences = json["includeVerseReferences"].toBool(false);
    item->m_includeHeaderSlide = json["includeHeaderSlide"].toBool(true);
    item->m_isPurged = json["isPurged"].toBool(false);

    // Deserialize cached verses
    if (!item->m_isPurged && json.contains("verses")) {
        QJsonArray versesArray = json["verses"].toArray();
        for (const QJsonValue& val : versesArray) {
            QJsonObject verseJson = val.toObject();
            EsvVerse verse;
            verse.number = verseJson["number"].toInt();
            verse.text = verseJson["text"].toString();
            item->m_verses.append(verse);
        }
    }

    // Edits are found by the text they were made on
    if (item->m_includeVerseReferences)
        item->moveEdits(item->generateSlides(true), item->generateSlides(false));

    return item;
}

} // namespace Clarity
