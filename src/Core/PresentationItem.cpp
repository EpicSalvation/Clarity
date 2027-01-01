// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "PresentationItem.h"
#include "PictureJson.h"
#include <QCryptographicHash>
#include <QDebug>
#include <QHash>
#include <QJsonArray>

namespace Clarity {

namespace {

/// Identifies a generated slide by its text (template slides keep it in zones).
QString textHash(const Slide& slide)
{
    QString text = slide.text();
    for (const TextZone& zone : slide.textZones())
        text += '\n' + zone.text;
    return QString::fromLatin1(
        QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex());
}

void copyText(const Slide& from, Slide& to)
{
    to.setText(from.text());
    to.setRichText(from.richText());
    to.setSlideTemplate(from.slideTemplate());
    to.setTextZones(from.textZones());
}

bool sameText(const Slide& a, const Slide& b)
{
    if (a.slideTemplate() != b.slideTemplate())
        return false;
    // Template slides only show their zones. Their plain text is unused, and
    // the editor empties it, so it must not count as a difference.
    if (a.slideTemplate() != SlideTemplate::Blank)
        return a.textZones() == b.textZones();
    return a.text() == b.text() && a.richText() == b.richText();
}

} // namespace

PresentationItem::PresentationItem(QObject* parent)
    : QObject(parent)
    , m_uuid(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_hasCustomStyle(false)
    , m_defaultAutoAdvanceDuration(0)
    , m_cacheValid(false)
{
}

QString PresentationItem::typeName() const
{
    switch (type()) {
        case SongItemType:        return QStringLiteral("song");
        case ScriptureItemType:   return QStringLiteral("scripture");
        case CustomSlideItemType: return QStringLiteral("customSlide");
        case SlideGroupItemType:  return QStringLiteral("slideGroup");
        case EsvScriptureItemType: return QStringLiteral("esvScripture");
        case ApiBibleScriptureItemType: return QStringLiteral("apiBibleScripture");
    }
    return QStringLiteral("unknown");
}

QList<Slide> PresentationItem::cachedSlides() const
{
    if (!m_cacheValid) {
        m_cachedSlides = generateSlides();
        matchEditsToSlides(m_cachedSlides);

        // Apply per-slide style overrides on top of generated slides
        for (auto it = m_perSlideStyles.constBegin(); it != m_perSlideStyles.constEnd(); ++it) {
            if (it.key() >= 0 && it.key() < m_cachedSlides.count()) {
                it.value().applyTo(m_cachedSlides[it.key()]);
                // Per-slide overrides represent explicit user choices
                m_cachedSlides[it.key()].setHasExplicitBackground(true);
            }
        }

        // Apply the user's other edits
        for (auto it = m_slideEdits.constBegin(); it != m_slideEdits.constEnd(); ++it) {
            if (it.key() < 0 || it.key() >= m_cachedSlides.count())
                continue;
            Slide& slide = m_cachedSlides[it.key()];
            const SlideEdit& edit = it.value();

            // If the text was since changed in the library, that is the newer
            // version: show it rather than the edit of the old one. The rest
            // still applies as long as this is the same verse or chorus.
            const bool sourceUnchanged = textHash(slide) == edit.sourceHash;
            if (!sourceUnchanged && slide.groupLabel() != edit.section)
                continue;
            if (edit.hasText) {
                if (sourceUnchanged)
                    copyText(edit.values, slide);
                else
                    qWarning() << "Edited slide" << it.key() << "of" << displayName()
                               << "shows the library's text, which changed after the edit";
            }
            slide.setNotes(edit.values.notes());
            slide.setTransitionType(edit.values.transitionType());
            slide.setTransitionDuration(edit.values.transitionDuration());
            slide.setAutoAdvanceDuration(edit.values.autoAdvanceDuration());
            if (edit.ownBackground)
                slide.setHasExplicitBackground(*edit.ownBackground);
        }

        m_cacheValid = true;
    }
    return m_cachedSlides;
}

void PresentationItem::matchEditsToSlides(const QList<Slide>& generated) const
{
    // Styles saved by older versions have no record of their slide yet
    for (auto it = m_perSlideStyles.constBegin(); it != m_perSlideStyles.constEnd(); ++it) {
        if (!m_slideEdits.contains(it.key()))
            m_slideEdits.insert(it.key(), SlideEdit());
    }
    if (m_slideEdits.isEmpty())
        return;

    // All slides with a given text, in order: {hash of "chorus": [2, 4]}
    QHash<QString, QList<int>> slidesByHash;
    QStringList hashes;
    for (int i = 0; i < generated.count(); ++i) {
        hashes << textHash(generated[i]);
        slidesByHash[hashes.last()] << i;
    }

    QMap<int, SlideStyle> styles;
    QMap<int, SlideEdit> edits;
    const auto place = [&](int from, int to, const SlideEdit& edit) {
        if (edits.contains(to)) {
            qWarning() << "Dropped an edit of" << displayName()
                       << "because its slide no longer exists";
            return;
        }
        edits.insert(to, edit);
        if (m_perSlideStyles.contains(from))
            styles.insert(to, m_perSlideStyles[from]);
    };

    // Edits whose slide was found go first, so that they get their place
    QList<int> notFound;
    for (auto it = m_slideEdits.constBegin(); it != m_slideEdits.constEnd(); ++it) {
        SlideEdit edit = it.value();
        int index = it.key();
        const bool inRange = index >= 0 && index < generated.count();

        if (edit.sourceHash.isEmpty() && inRange) {
            edit.sourceHash = hashes[index];
            edit.section = generated[index].groupLabel();
        }

        const QList<int> candidates = slidesByHash.value(edit.sourceHash);
        if (edit.occurrence < 0 && inRange && hashes[index] == edit.sourceHash) {
            edit.occurrence = candidates.indexOf(index);
        } else if (edit.occurrence >= 0 && !candidates.isEmpty()) {
            edit.occurrence = qMin(edit.occurrence, int(candidates.count()) - 1);
            index = candidates[edit.occurrence];
        } else {
            notFound << index;
            continue;
        }
        place(it.key(), index, edit);
    }
    for (int index : notFound)
        place(index, index, m_slideEdits[index]);

    m_slideEdits = edits;
    m_perSlideStyles = styles;
}

void PresentationItem::moveEdits(const QList<Slide>& before, const QList<Slide>& after)
{
    QHash<QString, QString> newHashes;
    for (int i = 0; i < before.count() && i < after.count(); ++i)
        newHashes.insert(textHash(before[i]), textHash(after[i]));
    for (SlideEdit& edit : m_slideEdits)
        edit.sourceHash = newHashes.value(edit.sourceHash, edit.sourceHash);
    invalidateSlideCache();
}

void PresentationItem::discardTextEdits()
{
    for (SlideEdit& edit : m_slideEdits) {
        edit.hasText = false;
        copyText(Slide(), edit.values);
    }
    invalidateSlideCache();
}

void PresentationItem::editSlide(int slideIndex, const Slide& edited)
{
    const QList<Slide> current = cachedSlides();
    const QList<Slide> generated = generateSlides();
    if (slideIndex < 0 || slideIndex >= current.count() || slideIndex >= generated.count()) {
        qWarning() << "Cannot edit slide" << slideIndex << "of" << displayName();
        return;
    }
    const Slide& before = current[slideIndex];

    // A new edit is based on the text as it is now
    SlideEdit edit;
    edit.hasText = !sameText(edited, generated[slideIndex]);
    if (edit.hasText)
        copyText(edited, edit.values);
    edit.values.setNotes(edited.notes());
    edit.values.setTransitionType(edited.transitionType());
    edit.values.setTransitionDuration(edited.transitionDuration());
    edit.values.setAutoAdvanceDuration(edited.autoAdvanceDuration());

    // Only store a style if the look was changed. A style gives the slide its
    // own background, so storing one along with, say, a note would stop the
    // slide from inheriting the background of the slides before it.
    const SlideStyle style = SlideStyle::fromSlide(edited);
    if (!(style == SlideStyle::fromSlide(before))
        || (edited.hasExplicitBackground() && !before.hasExplicitBackground())) {
        m_perSlideStyles[slideIndex] = style;
    }
    const bool ownByDefault = m_perSlideStyles.contains(slideIndex)
        || generated[slideIndex].hasExplicitBackground();
    if (edited.hasExplicitBackground() != ownByDefault)
        edit.ownBackground = edited.hasExplicitBackground();

    m_slideEdits[slideIndex] = edit;
    invalidateSlideCache();
    emit itemChanged();
}

void PresentationItem::rearrangeSlideEdits(const QList<int>& oldIndices)
{
    QMap<int, SlideStyle> styles;
    QMap<int, SlideEdit> edits;
    for (int i = 0; i < oldIndices.count(); ++i) {
        const int old = oldIndices[i];
        if (m_perSlideStyles.contains(old))
            styles.insert(i, m_perSlideStyles[old]);
        if (m_slideEdits.contains(old)) {
            SlideEdit edit = m_slideEdits[old];
            // The 2nd chorus may be the 1st one now: count again next time
            edit.occurrence = -1;
            edits.insert(i, edit);
        }
    }
    m_perSlideStyles = styles;
    m_slideEdits = edits;
}

int PresentationItem::slideCount() const
{
    return cachedSlides().count();
}

void PresentationItem::invalidateSlideCache()
{
    m_cacheValid = false;
    m_cachedSlides.clear();
    emit slideCacheInvalidated();
}

void PresentationItem::setItemStyle(const SlideStyle& style)
{
    m_itemStyle = style;
    m_hasCustomStyle = true;
    m_perSlideStyles.clear();  // Group-level style supersedes per-slide overrides
    for (SlideEdit& edit : m_slideEdits) {
        edit.ownBackground.reset();
        // Edited template slides carry their own fonts and colors. Restyle them
        // the way the scripture items style theirs, or they'd keep the old look.
        QList<TextZone> zones = edit.values.textZones();
        for (TextZone& zone : zones) {
            zone.textColor = style.textColor;
            zone.fontFamily = style.fontFamily;
            if (zone.id != "reference")
                zone.fontSize = style.fontSize;
        }
        edit.values.setTextZones(zones);
    }
    invalidateSlideCache();
    emit itemChanged();
}

void PresentationItem::clearCustomStyle()
{
    m_hasCustomStyle = false;
    m_itemStyle = SlideStyle();  // Reset to defaults
    invalidateSlideCache();
    emit itemChanged();
}

void PresentationItem::setSlideStyleOverride(int slideIndex, const SlideStyle& style)
{
    cachedSlides();   // brings the slide numbers of existing edits up to date
    m_perSlideStyles[slideIndex] = style;
    // Picking a style includes its background
    if (m_slideEdits.contains(slideIndex))
        m_slideEdits[slideIndex].ownBackground.reset();
    invalidateSlideCache();
    emit itemChanged();
}

void PresentationItem::clearSlideStyleOverride(int slideIndex)
{
    if (m_perSlideStyles.remove(slideIndex) > 0) {
        invalidateSlideCache();
        emit itemChanged();
    }
}

void PresentationItem::setDefaultAutoAdvanceDuration(int seconds)
{
    if (m_defaultAutoAdvanceDuration != seconds) {
        m_defaultAutoAdvanceDuration = qMax(0, seconds);
        emit itemChanged();
    }
}

int PresentationItem::effectiveAutoAdvanceDuration(int slideIndex) const
{
    // Per-slide override takes priority (if slide has autoAdvanceDuration > 0)
    QList<Slide> slides = cachedSlides();
    if (slideIndex >= 0 && slideIndex < slides.count()) {
        int perSlide = slides.at(slideIndex).autoAdvanceDuration();
        if (perSlide > 0) {
            return perSlide;
        }
    }
    // Fall back to item-level default
    return m_defaultAutoAdvanceDuration;
}

QJsonObject PresentationItem::toJson() const
{
    return baseToJson();
}

QJsonObject PresentationItem::baseToJson() const
{
    QJsonObject json;
    json["type"] = typeName();
    json["uuid"] = m_uuid;

    if (m_hasCustomStyle) {
        QJsonObject styleJson;
        styleJson["backgroundColor"] = m_itemStyle.backgroundColor.name();
        styleJson["textColor"] = m_itemStyle.textColor.name();
        styleJson["fontFamily"] = m_itemStyle.fontFamily;
        styleJson["fontSize"] = m_itemStyle.fontSize;

        // Background type
        QString bgTypeStr = "solidColor";
        if (m_itemStyle.backgroundType == Slide::Gradient) {
            bgTypeStr = "gradient";
        } else if (m_itemStyle.backgroundType == Slide::Image) {
            bgTypeStr = "image";
        } else if (m_itemStyle.backgroundType == Slide::Video) {
            bgTypeStr = "video";
        }
        styleJson["backgroundType"] = bgTypeStr;

        if (m_itemStyle.backgroundType == Slide::Gradient) {
            QJsonArray stopsArray;
            for (const auto& stop : m_itemStyle.gradientStops) {
                QJsonObject stopObj;
                stopObj["position"] = stop.position;
                stopObj["color"] = stop.color.name(QColor::HexArgb);
                stopsArray.append(stopObj);
            }
            styleJson["gradientStops"] = stopsArray;
            styleJson["gradientType"] = (m_itemStyle.gradientType == RadialGradient) ? "radial" : "linear";
            styleJson["gradientAngle"] = m_itemStyle.gradientAngle;
            styleJson["radialCenterX"] = m_itemStyle.radialCenterX;
            styleJson["radialCenterY"] = m_itemStyle.radialCenterY;
            styleJson["radialRadius"] = m_itemStyle.radialRadius;
            // Legacy compat
            if (!m_itemStyle.gradientStops.isEmpty()) {
                styleJson["gradientStartColor"] = m_itemStyle.gradientStops.first().color.name();
                styleJson["gradientEndColor"] = m_itemStyle.gradientStops.last().color.name();
            }
        } else if (m_itemStyle.backgroundType == Slide::Image) {
            styleJson["backgroundImagePath"] = m_itemStyle.backgroundImagePath;
            if (!m_itemStyle.backgroundImageData.isEmpty()) {
                styleJson["backgroundImageData"] = PictureJson::write(m_itemStyle.backgroundImageData);
            }
        } else if (m_itemStyle.backgroundType == Slide::Video) {
            styleJson["backgroundVideoPath"] = m_itemStyle.backgroundVideoPath;
            styleJson["videoLoop"] = m_itemStyle.videoLoop;
        }

        m_itemStyle.writeLegibilityJson(styleJson);
        json["style"] = styleJson;
    }

    // Auto-advance timer (item-level default)
    if (m_defaultAutoAdvanceDuration > 0) {
        json["defaultAutoAdvanceDuration"] = m_defaultAutoAdvanceDuration;
    }

    // Serialize per-slide style overrides
    if (!m_perSlideStyles.isEmpty()) {
        QJsonObject slideStylesJson;
        for (auto it = m_perSlideStyles.constBegin(); it != m_perSlideStyles.constEnd(); ++it) {
            QJsonObject ssJson;
            ssJson["backgroundColor"] = it.value().backgroundColor.name();
            ssJson["textColor"] = it.value().textColor.name();
            ssJson["fontFamily"] = it.value().fontFamily;
            ssJson["fontSize"] = it.value().fontSize;

            QString bgTypeStr = "solidColor";
            if (it.value().backgroundType == Slide::Gradient) {
                bgTypeStr = "gradient";
                QJsonArray stopsArr;
                for (const auto& stop : it.value().gradientStops) {
                    QJsonObject so;
                    so["position"] = stop.position;
                    so["color"] = stop.color.name(QColor::HexArgb);
                    stopsArr.append(so);
                }
                ssJson["gradientStops"] = stopsArr;
                ssJson["gradientType"] = (it.value().gradientType == RadialGradient) ? "radial" : "linear";
                ssJson["gradientAngle"] = it.value().gradientAngle;
                ssJson["radialCenterX"] = it.value().radialCenterX;
                ssJson["radialCenterY"] = it.value().radialCenterY;
                ssJson["radialRadius"] = it.value().radialRadius;
                if (!it.value().gradientStops.isEmpty()) {
                    ssJson["gradientStartColor"] = it.value().gradientStops.first().color.name();
                    ssJson["gradientEndColor"] = it.value().gradientStops.last().color.name();
                }
            } else if (it.value().backgroundType == Slide::Image) {
                bgTypeStr = "image";
                ssJson["backgroundImagePath"] = it.value().backgroundImagePath;
                if (!it.value().backgroundImageData.isEmpty()) {
                    ssJson["backgroundImageData"] = PictureJson::write(it.value().backgroundImageData);
                }
            } else if (it.value().backgroundType == Slide::Video) {
                bgTypeStr = "video";
                ssJson["backgroundVideoPath"] = it.value().backgroundVideoPath;
                ssJson["videoLoop"] = it.value().videoLoop;
            }
            ssJson["backgroundType"] = bgTypeStr;
            it.value().writeLegibilityJson(ssJson);

            slideStylesJson[QString::number(it.key())] = ssJson;
        }
        json["slideStyles"] = slideStylesJson;
    }

    // Serialize per-slide edits
    if (!m_slideEdits.isEmpty()) {
        QJsonArray editsJson;
        for (auto it = m_slideEdits.constBegin(); it != m_slideEdits.constEnd(); ++it) {
            const SlideEdit& edit = it.value();
            // Of the slide's many fields, only these belong to an edit
            const QJsonObject values = edit.values.toJson();
            QJsonObject editJson;
            for (const char* key : {"notes", "transitionType", "transitionDuration",
                                    "autoAdvanceDuration"}) {
                if (values.contains(key))
                    editJson[key] = values[key];
            }
            if (edit.hasText) {
                for (const char* key : {"text", "richText", "slideTemplate", "textZones"}) {
                    if (values.contains(key))
                        editJson[key] = values[key];
                }
            }
            if (edit.ownBackground)
                editJson["ownBackground"] = *edit.ownBackground;
            editJson["index"] = it.key();
            editJson["sourceHash"] = edit.sourceHash;
            editJson["occurrence"] = edit.occurrence;
            editJson["section"] = edit.section;
            editsJson.append(editJson);
        }
        json["slideEdits"] = editsJson;
    }

    return json;
}

void PresentationItem::applyBaseJson(const QJsonObject& json)
{
    m_uuid = json["uuid"].toString(QUuid::createUuid().toString(QUuid::WithoutBraces));

    if (json.contains("style")) {
        QJsonObject styleJson = json["style"].toObject();
        m_itemStyle.backgroundColor = colorFromJson(styleJson["backgroundColor"], "#1e3a8a");
        m_itemStyle.textColor = colorFromJson(styleJson["textColor"], "#ffffff");
        m_itemStyle.fontFamily = styleJson["fontFamily"].toString("Arial");
        m_itemStyle.fontSize = fontSizeFromJson(styleJson["fontSize"]);

        // Background type
        QString bgTypeStr = styleJson["backgroundType"].toString("solidColor");
        if (bgTypeStr == "gradient") {
            m_itemStyle.backgroundType = Slide::Gradient;
            if (styleJson.contains("gradientStops")) {
                m_itemStyle.gradientStops.clear();
                QJsonArray sa = styleJson["gradientStops"].toArray();
                for (const auto& v : sa) {
                    QJsonObject so = v.toObject();
                    m_itemStyle.gradientStops.append(GradientStop(so["position"].toDouble(), colorFromJson(so["color"], "#000000")));
                }
                while (m_itemStyle.gradientStops.size() < 2)
                    m_itemStyle.gradientStops.append(GradientStop(1.0, QColor("#60a5fa")));
            } else {
                m_itemStyle.gradientStops = {
                    GradientStop(0.0, colorFromJson(styleJson["gradientStartColor"], "#1e3a8a")),
                    GradientStop(1.0, colorFromJson(styleJson["gradientEndColor"], "#60a5fa"))
                };
            }
            QString gt = styleJson["gradientType"].toString("linear");
            m_itemStyle.gradientType = (gt == "radial") ? RadialGradient : LinearGradient;
            m_itemStyle.gradientAngle = styleJson["gradientAngle"].toInt(135);
            m_itemStyle.radialCenterX = styleJson["radialCenterX"].toDouble(0.5);
            m_itemStyle.radialCenterY = styleJson["radialCenterY"].toDouble(0.5);
            m_itemStyle.radialRadius = styleJson["radialRadius"].toDouble(0.5);
        } else if (bgTypeStr == "image") {
            m_itemStyle.backgroundType = Slide::Image;
            m_itemStyle.backgroundImagePath = styleJson["backgroundImagePath"].toString();
            if (styleJson.contains("backgroundImageData")) {
                m_itemStyle.backgroundImageData = PictureJson::read(
                    styleJson["backgroundImageData"].toString());
            }
        } else if (bgTypeStr == "video") {
            m_itemStyle.backgroundType = Slide::Video;
            m_itemStyle.backgroundVideoPath = styleJson["backgroundVideoPath"].toString();
            m_itemStyle.videoLoop = styleJson["videoLoop"].toBool(true);
        } else {
            m_itemStyle.backgroundType = Slide::SolidColor;
        }

        m_itemStyle.readLegibilityJson(styleJson);
        m_hasCustomStyle = true;
    }

    // Auto-advance timer (item-level default)
    m_defaultAutoAdvanceDuration = json["defaultAutoAdvanceDuration"].toInt(0);

    // Deserialize per-slide style overrides
    if (json.contains("slideStyles")) {
        QJsonObject slideStylesJson = json["slideStyles"].toObject();
        for (auto it = slideStylesJson.constBegin(); it != slideStylesJson.constEnd(); ++it) {
            bool ok;
            int slideIndex = it.key().toInt(&ok);
            if (!ok) continue;

            QJsonObject ssJson = it.value().toObject();
            SlideStyle style;
            style.backgroundColor = colorFromJson(ssJson["backgroundColor"], "#1e3a8a");
            style.textColor = colorFromJson(ssJson["textColor"], "#ffffff");
            style.fontFamily = ssJson["fontFamily"].toString("Arial");
            style.fontSize = fontSizeFromJson(ssJson["fontSize"]);

            QString bgTypeStr = ssJson["backgroundType"].toString("solidColor");
            if (bgTypeStr == "gradient") {
                style.backgroundType = Slide::Gradient;
                if (ssJson.contains("gradientStops")) {
                    style.gradientStops.clear();
                    QJsonArray sa = ssJson["gradientStops"].toArray();
                    for (const auto& v : sa) {
                        QJsonObject so = v.toObject();
                        style.gradientStops.append(GradientStop(so["position"].toDouble(), colorFromJson(so["color"], "#000000")));
                    }
                    while (style.gradientStops.size() < 2)
                        style.gradientStops.append(GradientStop(1.0, QColor("#60a5fa")));
                } else {
                    style.gradientStops = {
                        GradientStop(0.0, colorFromJson(ssJson["gradientStartColor"], "#1e3a8a")),
                        GradientStop(1.0, colorFromJson(ssJson["gradientEndColor"], "#60a5fa"))
                    };
                }
                QString gt = ssJson["gradientType"].toString("linear");
                style.gradientType = (gt == "radial") ? RadialGradient : LinearGradient;
                style.gradientAngle = ssJson["gradientAngle"].toInt(135);
                style.radialCenterX = ssJson["radialCenterX"].toDouble(0.5);
                style.radialCenterY = ssJson["radialCenterY"].toDouble(0.5);
                style.radialRadius = ssJson["radialRadius"].toDouble(0.5);
            } else if (bgTypeStr == "image") {
                style.backgroundType = Slide::Image;
                style.backgroundImagePath = ssJson["backgroundImagePath"].toString();
                if (ssJson.contains("backgroundImageData")) {
                    style.backgroundImageData = PictureJson::read(
                        ssJson["backgroundImageData"].toString());
                }
            } else if (bgTypeStr == "video") {
                style.backgroundType = Slide::Video;
                style.backgroundVideoPath = ssJson["backgroundVideoPath"].toString();
                style.videoLoop = ssJson["videoLoop"].toBool(true);
            } else {
                style.backgroundType = Slide::SolidColor;
            }

            style.readLegibilityJson(ssJson);
            m_perSlideStyles[slideIndex] = style;
        }
    }

    // Deserialize per-slide edits
    const QJsonArray editsJson = json["slideEdits"].toArray();
    for (const QJsonValue& value : editsJson) {
        const QJsonObject editJson = value.toObject();
        const int index = editJson["index"].toInt(-1);
        if (index < 0) {
            qWarning() << "Ignoring a slide edit without a valid slide number";
            continue;
        }
        SlideEdit edit;
        edit.sourceHash = editJson["sourceHash"].toString();
        edit.occurrence = editJson["occurrence"].toInt(-1);
        edit.section = editJson["section"].toString();
        edit.hasText = editJson.contains("text");
        if (editJson.contains("ownBackground"))
            edit.ownBackground = editJson["ownBackground"].toBool();
        edit.values = Slide::fromJson(editJson);
        m_slideEdits[index] = edit;
    }
}

void PresentationItem::applyStyleToSlide(Slide& slide) const
{
    if (m_hasCustomStyle) {
        m_itemStyle.applyTo(slide);
    }
}

// Static factory method - implemented after subclasses are defined
// Forward declarations are used here; full implementation requires subclass headers
PresentationItem* PresentationItem::fromJson(const QJsonObject& json,
                                              SongLibrary* songLibrary,
                                              BibleDatabase* bibleDatabase)
{
    Q_UNUSED(songLibrary)
    Q_UNUSED(bibleDatabase)

    QString typeName = json["type"].toString();

    // This factory method will be completed after subclass implementations
    // For now, return nullptr - subclasses register themselves
    // The actual implementation uses dynamic type registration

    // Note: Full implementation is in a separate compilation unit to avoid
    // circular dependencies. See PresentationItemFactory.cpp
    qWarning("PresentationItem::fromJson called - subclass factory not yet linked");
    Q_UNUSED(typeName)

    return nullptr;
}

} // namespace Clarity
