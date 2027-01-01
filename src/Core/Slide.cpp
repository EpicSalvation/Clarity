// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "Slide.h"
#include "PictureJson.h"
#include <QDebug>
#include <QJsonDocument>
#include <algorithm>

namespace Clarity {

QColor colorFromJson(const QJsonValue& value, const char* fallback)
{
    if (value.isUndefined() || value.isNull())
        return QColor(fallback);
    const QColor color(value.toString());
    if (color.isValid())
        return color;
    qWarning() << "Not a color:" << value << "- using" << fallback;
    return QColor(fallback);
}

int fontSizeFromJson(const QJsonValue& value, int fallback)
{
    const int size = value.toInt(fallback);
    if (size > 0)
        return size;
    qWarning() << "Not a font size:" << value << "- using" << fallback;
    return fallback;
}

Slide::Slide()
    : m_backgroundColor("#1e3a8a")
    , m_textColor("#ffffff")
    , m_fontFamily("Arial")
    , m_fontSize(48)
    , m_backgroundType(SolidColor)
    , m_gradientStops({GradientStop(0.0, QColor("#1e3a8a")), GradientStop(1.0, QColor("#60a5fa"))})
    , m_gradientType(LinearGradient)
    , m_gradientAngle(135)
    , m_radialCenterX(0.5)
    , m_radialCenterY(0.5)
    , m_radialRadius(0.5)
    , m_videoLoop(true)
    , m_dropShadowEnabled(true)
    , m_dropShadowColor("#000000")
    , m_dropShadowOffsetX(2)
    , m_dropShadowOffsetY(2)
    , m_dropShadowBlur(0)
    , m_overlayEnabled(false)
    , m_overlayColor("#80000000")  // 50% black
    , m_overlayBlur(0)
    , m_textContainerEnabled(false)
    , m_textContainerColor("#80000000")  // 50% black
    , m_textContainerPadding(20)
    , m_textContainerRadius(8)
    , m_textContainerBlur(0)
    , m_textBandEnabled(false)
    , m_textBandColor("#80000000")  // 50% black
    , m_textBandBlur(0)
    , m_transitionDuration(-1)
    , m_autoAdvanceDuration(0)
    , m_groupIndex(-1)
    , m_hasExplicitBackground(true)
    , m_slideTemplate(SlideTemplate::Blank)
{
}

Slide::Slide(const QString& text, const QColor& backgroundColor, const QColor& textColor)
    : m_text(text)
    , m_backgroundColor(backgroundColor)
    , m_textColor(textColor)
    , m_fontFamily("Arial")
    , m_fontSize(48)
    , m_backgroundType(SolidColor)
    , m_gradientStops({GradientStop(0.0, QColor("#1e3a8a")), GradientStop(1.0, QColor("#60a5fa"))})
    , m_gradientType(LinearGradient)
    , m_gradientAngle(135)
    , m_radialCenterX(0.5)
    , m_radialCenterY(0.5)
    , m_radialRadius(0.5)
    , m_videoLoop(true)
    , m_dropShadowEnabled(true)
    , m_dropShadowColor("#000000")
    , m_dropShadowOffsetX(2)
    , m_dropShadowOffsetY(2)
    , m_dropShadowBlur(0)
    , m_overlayEnabled(false)
    , m_overlayColor("#80000000")  // 50% black
    , m_overlayBlur(0)
    , m_textContainerEnabled(false)
    , m_textContainerColor("#80000000")  // 50% black
    , m_textContainerPadding(20)
    , m_textContainerRadius(8)
    , m_textContainerBlur(0)
    , m_textBandEnabled(false)
    , m_textBandColor("#80000000")  // 50% black
    , m_textBandBlur(0)
    , m_transitionDuration(-1)
    , m_autoAdvanceDuration(0)
    , m_groupIndex(-1)
    , m_hasExplicitBackground(true)
    , m_slideTemplate(SlideTemplate::Blank)
{
}

QJsonObject Slide::toJson() const
{
    QJsonObject json;
    json["text"] = m_text;
    if (!m_richText.isEmpty()) {
        json["richText"] = m_richText;
    }
    json["backgroundColor"] = m_backgroundColor.name();
    json["textColor"] = m_textColor.name();
    json["fontFamily"] = m_fontFamily;
    json["fontSize"] = m_fontSize;

    // Phase 2: Background type and image data
    QString bgTypeString;
    switch (m_backgroundType) {
        case SolidColor:
            bgTypeString = "solidColor";
            break;
        case Image:
            bgTypeString = "image";
            break;
        case Gradient:
            bgTypeString = "gradient";
            break;
        case Video:
            bgTypeString = "video";
            break;
    }
    json["backgroundType"] = bgTypeString;

    // Only include image data if background type is Image
    if (m_backgroundType == Image) {
        json["backgroundImagePath"] = m_backgroundImagePath;
        json["backgroundImageData"] = PictureJson::write(m_backgroundImageData);
    }

    // Include gradient data if background type is Gradient
    if (m_backgroundType == Gradient) {
        // Multi-stop gradient array
        QJsonArray stopsArray;
        for (const auto& stop : m_gradientStops) {
            QJsonObject stopObj;
            stopObj["position"] = stop.position;
            stopObj["color"] = stop.color.name(QColor::HexArgb);
            stopsArray.append(stopObj);
        }
        json["gradientStops"] = stopsArray;
        json["gradientType"] = (m_gradientType == RadialGradient) ? "radial" : "linear";
        json["gradientAngle"] = m_gradientAngle;

        // Radial-specific fields
        if (m_gradientType == RadialGradient) {
            json["radialCenterX"] = m_radialCenterX;
            json["radialCenterY"] = m_radialCenterY;
            json["radialRadius"] = m_radialRadius;
        }

        // Legacy fields for backward compat with older readers
        if (!m_gradientStops.isEmpty()) {
            json["gradientStartColor"] = m_gradientStops.first().color.name();
            json["gradientEndColor"] = m_gradientStops.last().color.name();
        }
    }

    // Include video data if background type is Video
    if (m_backgroundType == Video) {
        json["backgroundVideoPath"] = m_backgroundVideoPath;
        json["videoLoop"] = m_videoLoop;
    }

    // Phase 3: Per-slide transition override (only include if set)
    if (!m_transitionType.isEmpty()) {
        json["transitionType"] = m_transitionType;
    }
    if (m_transitionDuration >= 0) {
        json["transitionDuration"] = m_transitionDuration;
    }

    // Phase 4: Auto-advance timer (only include if enabled)
    if (m_autoAdvanceDuration > 0) {
        json["autoAdvanceDuration"] = m_autoAdvanceDuration;
    }

    // Phase 3: Presenter notes (only include if not empty)
    if (!m_notes.isEmpty()) {
        json["notes"] = m_notes;
    }

    // Section grouping metadata (only include when set)
    if (!m_groupLabel.isEmpty()) {
        json["groupLabel"] = m_groupLabel;
    }
    if (m_groupIndex >= 0) {
        json["groupIndex"] = m_groupIndex;
    }

    // Cascading background: only serialize when false (true is default)
    if (!m_hasExplicitBackground) {
        json["hasExplicitBackground"] = false;
    }

    // Text legibility. The settings are written even if the effect is off, so
    // that they are still there when it is switched on again.

    // Drop shadow
    json["dropShadowEnabled"] = m_dropShadowEnabled;
    json["dropShadowColor"] = m_dropShadowColor.name(QColor::HexArgb);
    json["dropShadowOffsetX"] = m_dropShadowOffsetX;
    json["dropShadowOffsetY"] = m_dropShadowOffsetY;
    json["dropShadowBlur"] = m_dropShadowBlur;

    // Phase 3: Text legibility - Background overlay and blur
    json["overlayEnabled"] = m_overlayEnabled;
    json["overlayColor"] = m_overlayColor.name(QColor::HexArgb);
    // Blur is independent of overlay enable — always serialize
    json["overlayBlur"] = m_overlayBlur;

    // Phase 3: Text legibility - Text container
    json["textContainerEnabled"] = m_textContainerEnabled;
    json["textContainerColor"] = m_textContainerColor.name(QColor::HexArgb);
    json["textContainerPadding"] = m_textContainerPadding;
    json["textContainerRadius"] = m_textContainerRadius;
    json["textContainerBlur"] = m_textContainerBlur;

    // Phase 3: Text legibility - Text band
    json["textBandEnabled"] = m_textBandEnabled;
    json["textBandColor"] = m_textBandColor.name(QColor::HexArgb);
    json["textBandBlur"] = m_textBandBlur;

    // Phase 4: Slide template and text zones (only serialize when non-default)
    if (m_slideTemplate != SlideTemplate::Blank) {
        QString tmplStr;
        switch (m_slideTemplate) {
            case SlideTemplate::Title:     tmplStr = "title"; break;
            case SlideTemplate::TitleBody: tmplStr = "titleBody"; break;
            case SlideTemplate::Scripture: tmplStr = "scripture"; break;
            default: break;
        }
        if (!tmplStr.isEmpty())
            json["slideTemplate"] = tmplStr;
    }
    if (!m_textZones.isEmpty()) {
        QJsonArray zonesArray;
        for (const auto& zone : m_textZones)
            zonesArray.append(zone.toJson());
        json["textZones"] = zonesArray;
    }

    return json;
}

Slide Slide::fromJson(const QJsonObject& json)
{
    Slide slide;
    slide.m_text = json["text"].toString();
    slide.m_richText = json["richText"].toString();  // May be empty/missing
    slide.m_backgroundColor = colorFromJson(json["backgroundColor"], "#1e3a8a");
    slide.m_textColor = colorFromJson(json["textColor"], "#ffffff");
    slide.m_fontFamily = json["fontFamily"].toString("Arial");
    slide.m_fontSize = fontSizeFromJson(json["fontSize"]);

    // Phase 2: Background type and image data
    QString bgTypeString = json["backgroundType"].toString("solidColor");
    if (bgTypeString == "image") {
        slide.m_backgroundType = Image;
        slide.m_backgroundImagePath = json["backgroundImagePath"].toString();

        slide.m_backgroundImageData = PictureJson::read(json["backgroundImageData"].toString());
    } else if (bgTypeString == "gradient") {
        slide.m_backgroundType = Gradient;

        // Try multi-stop array first; fall back to legacy start/end colors
        if (json.contains("gradientStops")) {
            slide.m_gradientStops.clear();
            QJsonArray stopsArray = json["gradientStops"].toArray();
            for (const auto& val : stopsArray) {
                QJsonObject stopObj = val.toObject();
                double pos = stopObj["position"].toDouble(0.0);
                QColor col = colorFromJson(stopObj["color"], "#000000");
                slide.m_gradientStops.append(GradientStop(pos, col));
            }
            // Sort by position and enforce minimum 2 stops
            std::sort(slide.m_gradientStops.begin(), slide.m_gradientStops.end(),
                      [](const GradientStop& a, const GradientStop& b) { return a.position < b.position; });
            while (slide.m_gradientStops.size() < 2) {
                slide.m_gradientStops.append(GradientStop(1.0, QColor("#60a5fa")));
            }
        } else {
            // Legacy: convert start/end colors to 2-stop list
            QColor startCol = colorFromJson(json["gradientStartColor"], "#1e3a8a");
            QColor endCol = colorFromJson(json["gradientEndColor"], "#60a5fa");
            slide.m_gradientStops = {GradientStop(0.0, startCol), GradientStop(1.0, endCol)};
        }

        // Gradient type
        QString gtStr = json["gradientType"].toString("linear");
        slide.m_gradientType = (gtStr == "radial") ? RadialGradient : LinearGradient;

        slide.m_gradientAngle = json["gradientAngle"].toInt(135);

        // Radial fields
        slide.m_radialCenterX = json["radialCenterX"].toDouble(0.5);
        slide.m_radialCenterY = json["radialCenterY"].toDouble(0.5);
        slide.m_radialRadius = json["radialRadius"].toDouble(0.5);
    } else if (bgTypeString == "video") {
        slide.m_backgroundType = Video;
        slide.m_backgroundVideoPath = json["backgroundVideoPath"].toString();
        slide.m_videoLoop = json["videoLoop"].toBool(true);
    } else {
        slide.m_backgroundType = SolidColor;
    }

    // Phase 3: Per-slide transition override
    if (json.contains("transitionType")) {
        slide.m_transitionType = json["transitionType"].toString();
    }
    if (json.contains("transitionDuration")) {
        slide.m_transitionDuration = json["transitionDuration"].toInt(-1);
    }

    // Phase 4: Auto-advance timer
    slide.m_autoAdvanceDuration = json["autoAdvanceDuration"].toInt(0);

    // Phase 3: Presenter notes
    if (json.contains("notes")) {
        slide.m_notes = json["notes"].toString();
    }

    // Section grouping metadata
    slide.m_groupLabel = json["groupLabel"].toString();
    slide.m_groupIndex = json["groupIndex"].toInt(-1);

    // Cascading background flag
    slide.m_hasExplicitBackground = json["hasExplicitBackground"].toBool(true);

    // Phase 3: Text legibility - Drop shadow
    slide.m_dropShadowEnabled = json["dropShadowEnabled"].toBool(true);
    if (json.contains("dropShadowColor")) {
        slide.m_dropShadowColor = colorFromJson(json["dropShadowColor"], "#000000");
    }
    slide.m_dropShadowOffsetX = json["dropShadowOffsetX"].toInt(2);
    slide.m_dropShadowOffsetY = json["dropShadowOffsetY"].toInt(2);
    slide.m_dropShadowBlur = json["dropShadowBlur"].toInt(0);

    // Phase 3: Text legibility - Background overlay
    slide.m_overlayEnabled = json["overlayEnabled"].toBool(false);
    if (json.contains("overlayColor")) {
        slide.m_overlayColor = colorFromJson(json["overlayColor"], "#80000000");
    }
    slide.m_overlayBlur = json["overlayBlur"].toInt(0);

    // Phase 3: Text legibility - Text container
    slide.m_textContainerEnabled = json["textContainerEnabled"].toBool(false);
    if (json.contains("textContainerColor")) {
        slide.m_textContainerColor = colorFromJson(json["textContainerColor"], "#80000000");
    }
    slide.m_textContainerPadding = json["textContainerPadding"].toInt(20);
    slide.m_textContainerRadius = json["textContainerRadius"].toInt(8);
    slide.m_textContainerBlur = json["textContainerBlur"].toInt(0);

    // Phase 3: Text legibility - Text band
    slide.m_textBandEnabled = json["textBandEnabled"].toBool(false);
    if (json.contains("textBandColor")) {
        slide.m_textBandColor = colorFromJson(json["textBandColor"], "#80000000");
    }
    slide.m_textBandBlur = json["textBandBlur"].toInt(0);

    // Phase 4: Slide template and text zones
    QString tmplStr = json["slideTemplate"].toString("blank");
    if (tmplStr == "title")          slide.m_slideTemplate = SlideTemplate::Title;
    else if (tmplStr == "titleBody") slide.m_slideTemplate = SlideTemplate::TitleBody;
    else if (tmplStr == "scripture") slide.m_slideTemplate = SlideTemplate::Scripture;
    else                             slide.m_slideTemplate = SlideTemplate::Blank;

    if (json.contains("textZones")) {
        QJsonArray zonesArray = json["textZones"].toArray();
        for (const auto& val : zonesArray)
            slide.m_textZones.append(TextZone::fromJson(val.toObject()));
    }

    return slide;
}

QString Slide::gradientStopsJson() const
{
    // Produce CSS-compatible color strings for the QML Canvas API.
    // Qt's HexArgb is #AARRGGBB but CSS 8-digit hex is #RRGGBBAA — they're
    // incompatible.  Use rgba() for colors with alpha, plain #RRGGBB otherwise.
    QJsonArray arr;
    for (const auto& stop : m_gradientStops) {
        QJsonObject obj;
        obj["p"] = stop.position;
        if (stop.color.alpha() < 255) {
            obj["c"] = QString("rgba(%1,%2,%3,%4)")
                .arg(stop.color.red())
                .arg(stop.color.green())
                .arg(stop.color.blue())
                .arg(stop.color.alphaF(), 0, 'f', 3);
        } else {
            obj["c"] = stop.color.name();  // #RRGGBB
        }
        arr.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QJsonObject TextZone::toJson() const
{
    QJsonObject json;
    json["id"] = id;
    json["text"] = text;
    if (!richText.isEmpty())
        json["richText"] = richText;
    json["textColor"] = textColor.name();
    json["fontFamily"] = fontFamily;
    json["fontSize"] = fontSize;
    json["x"] = x;
    json["y"] = y;
    json["width"] = width;
    json["height"] = height;
    json["horizontalAlignment"] = horizontalAlignment;
    json["verticalAlignment"] = verticalAlignment;

    // Per-zone legibility, also of effects that are off: Drop shadow
    json["dropShadowEnabled"] = dropShadowEnabled;
    json["dropShadowColor"] = dropShadowColor.name(QColor::HexArgb);
    json["dropShadowOffsetX"] = dropShadowOffsetX;
    json["dropShadowOffsetY"] = dropShadowOffsetY;
    json["dropShadowBlur"] = dropShadowBlur;

    // Per-zone legibility: Text container
    json["textContainerEnabled"] = textContainerEnabled;
    json["textContainerColor"] = textContainerColor.name(QColor::HexArgb);
    json["textContainerPadding"] = textContainerPadding;
    json["textContainerRadius"] = textContainerRadius;

    // Per-zone legibility: Text band
    json["textBandEnabled"] = textBandEnabled;
    json["textBandColor"] = textBandColor.name(QColor::HexArgb);

    return json;
}

TextZone TextZone::fromJson(const QJsonObject& json)
{
    TextZone zone;
    zone.id = json["id"].toString();
    zone.text = json["text"].toString();
    zone.richText = json["richText"].toString();
    zone.textColor = colorFromJson(json["textColor"], "#ffffff");
    zone.fontFamily = json["fontFamily"].toString("Arial");
    zone.fontSize = fontSizeFromJson(json["fontSize"]);
    zone.x = json["x"].toDouble(0.1);
    zone.y = json["y"].toDouble(0.0);
    zone.width = json["width"].toDouble(0.8);
    zone.height = json["height"].toDouble(1.0);
    zone.horizontalAlignment = json["horizontalAlignment"].toInt(1);
    zone.verticalAlignment = json["verticalAlignment"].toInt(1);

    // Per-zone legibility: Drop shadow
    zone.dropShadowEnabled = json["dropShadowEnabled"].toBool(true);
    if (json.contains("dropShadowColor"))
        zone.dropShadowColor = colorFromJson(json["dropShadowColor"], "#80000000");
    zone.dropShadowOffsetX = json["dropShadowOffsetX"].toInt(2);
    zone.dropShadowOffsetY = json["dropShadowOffsetY"].toInt(2);
    zone.dropShadowBlur = json["dropShadowBlur"].toInt(4);

    // Per-zone legibility: Text container
    zone.textContainerEnabled = json["textContainerEnabled"].toBool(false);
    if (json.contains("textContainerColor"))
        zone.textContainerColor = colorFromJson(json["textContainerColor"], "#80000000");
    zone.textContainerPadding = json["textContainerPadding"].toInt(20);
    zone.textContainerRadius = json["textContainerRadius"].toInt(8);

    // Per-zone legibility: Text band
    zone.textBandEnabled = json["textBandEnabled"].toBool(false);
    if (json.contains("textBandColor"))
        zone.textBandColor = colorFromJson(json["textBandColor"], "#80000000");

    return zone;
}

QString Slide::textZonesJson() const
{
    QJsonArray arr;
    for (const auto& zone : m_textZones) {
        QJsonObject obj;
        obj["id"] = zone.id;
        obj["text"] = zone.text;
        if (!zone.richText.isEmpty())
            obj["richText"] = zone.richText;
        obj["textColor"] = zone.textColor.name();
        obj["fontFamily"] = zone.fontFamily;
        obj["fontSize"] = zone.fontSize;
        obj["x"] = zone.x;
        obj["y"] = zone.y;
        obj["w"] = zone.width;
        obj["h"] = zone.height;
        obj["hAlign"] = zone.horizontalAlignment;
        obj["vAlign"] = zone.verticalAlignment;

        // Per-zone legibility (short keys for QML bridge)
        // QML color properties accept #AARRGGBB natively (same as Qt's HexArgb)
        obj["dsEnabled"] = zone.dropShadowEnabled;
        obj["dsColor"] = zone.dropShadowColor.name(QColor::HexArgb);
        obj["dsOffX"] = zone.dropShadowOffsetX;
        obj["dsOffY"] = zone.dropShadowOffsetY;
        obj["dsBlur"] = zone.dropShadowBlur;
        obj["tcEnabled"] = zone.textContainerEnabled;
        obj["tcColor"] = zone.textContainerColor.name(QColor::HexArgb);
        obj["tcPad"] = zone.textContainerPadding;
        obj["tcRad"] = zone.textContainerRadius;
        obj["tbEnabled"] = zone.textBandEnabled;
        obj["tbColor"] = zone.textBandColor.name(QColor::HexArgb);

        arr.append(obj);
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QList<TextZone> Slide::newTemplateZones(SlideTemplate tmpl, bool referenceAtBottom)
{
    QList<TextZone> zones = createTemplateZones(tmpl, referenceAtBottom);
    for (TextZone& zone : zones)
        zone.fontSize = zone.fontSize * DEFAULT_FONT_SIZE / 48;
    return zones;
}

QList<TextZone> Slide::createTemplateZones(SlideTemplate tmpl, bool referenceAtBottom)
{
    QList<TextZone> zones;
    switch (tmpl) {
        case SlideTemplate::Title: {
            TextZone title;
            title.id = "title";
            title.fontSize = 64;
            title.x = 0.1;  title.y = 0.15;
            title.width = 0.8;  title.height = 0.4;
            title.verticalAlignment = 2;  // bottom
            zones.append(title);

            TextZone subtitle;
            subtitle.id = "subtitle";
            subtitle.fontSize = 36;
            subtitle.x = 0.1;  subtitle.y = 0.6;
            subtitle.width = 0.8;  subtitle.height = 0.25;
            subtitle.verticalAlignment = 0;  // top
            zones.append(subtitle);
            break;
        }
        case SlideTemplate::TitleBody: {
            TextZone heading;
            heading.id = "title";
            heading.fontSize = 48;
            heading.x = 0.1;  heading.y = 0.05;
            heading.width = 0.8;  heading.height = 0.2;
            heading.verticalAlignment = 2;  // bottom
            zones.append(heading);

            TextZone body;
            body.id = "body";
            body.fontSize = 32;
            body.x = 0.1;  body.y = 0.3;
            body.width = 0.8;  body.height = 0.6;
            body.verticalAlignment = 0;  // top
            body.horizontalAlignment = 0;  // left
            zones.append(body);
            break;
        }
        case SlideTemplate::Scripture: {
            TextZone reference;
            reference.id = "reference";
            reference.fontSize = 36;
            reference.x = 0.1;
            reference.width = 0.8;

            TextZone verse;
            verse.id = "body";
            verse.fontSize = 40;
            verse.x = 0.1;
            verse.width = 0.8;

            if (referenceAtBottom) {
                // Body at top, reference at bottom
                verse.y = 0.05;
                verse.height = 0.65;
                verse.verticalAlignment = 1;  // center in available space

                reference.y = 0.80;
                reference.height = 0.15;
                reference.verticalAlignment = 0;  // top
            } else {
                // Reference at top (default), body below
                reference.y = 0.05;
                reference.height = 0.15;
                reference.verticalAlignment = 2;  // bottom

                verse.y = 0.25;
                verse.height = 0.65;
                verse.verticalAlignment = 1;  // center in available space
            }

            zones.append(reference);
            zones.append(verse);
            break;
        }
        case SlideTemplate::Blank:
        default:
            // No zones — uses legacy single-text path
            break;
    }
    return zones;
}

} // namespace Clarity
