// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Saving a slide and opening it again must not change it.
 *
 * Undo, the slide group library and the displays use the same JSON as files,
 * so whatever gets lost here is lost there too.
 */

#include "TestSupport.h"

#include "Core/CustomSlideItem.h"
#include "Core/Presentation.h"
#include "Core/Slide.h"
#include "Core/SlideGroupItem.h"
#include "Core/SlideGroupLibrary.h"
#include "Core/Song.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>
#include <QVariantMap>

#include <memory>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// Through text, as in a file
QJsonObject throughFile(const QJsonObject& json)
{
    return QJsonDocument::fromJson(QJsonDocument(json).toJson()).object();
}

Slide reopened(const Slide& slide)
{
    return Slide::fromJson(throughFile(slide.toJson()));
}

QString argb(const QColor& color)
{
    return color.isValid() ? color.name(QColor::HexArgb) : QStringLiteral("invalid");
}

QString describe(const QList<GradientStop>& stops)
{
    QStringList parts;
    for (const GradientStop& stop : stops)
        parts << QString::number(stop.position, 'g', 17) + ' ' + argb(stop.color);
    return parts.join(", ");
}

QVariantMap describe(const TextZone& z)
{
    return {
        {"id", z.id}, {"text", z.text}, {"richText", z.richText},
        {"textColor", argb(z.textColor)}, {"fontFamily", z.fontFamily}, {"fontSize", z.fontSize},
        {"x", z.x}, {"y", z.y}, {"width", z.width}, {"height", z.height},
        {"horizontalAlignment", z.horizontalAlignment},
        {"verticalAlignment", z.verticalAlignment},
        {"dropShadowEnabled", z.dropShadowEnabled}, {"dropShadowColor", argb(z.dropShadowColor)},
        {"dropShadowOffsetX", z.dropShadowOffsetX}, {"dropShadowOffsetY", z.dropShadowOffsetY},
        {"dropShadowBlur", z.dropShadowBlur},
        {"textContainerEnabled", z.textContainerEnabled},
        {"textContainerColor", argb(z.textContainerColor)},
        {"textContainerPadding", z.textContainerPadding},
        {"textContainerRadius", z.textContainerRadius},
        {"textBandEnabled", z.textBandEnabled}, {"textBandColor", argb(z.textBandColor)},
    };
}

/// Every field of a slide. A new field of Slide belongs here and in fullSlide().
QVariantMap describe(const Slide& s)
{
    QVariantMap map{
        {"text", s.text()}, {"richText", s.richText()},
        {"backgroundColor", argb(s.backgroundColor())}, {"textColor", argb(s.textColor())},
        {"fontFamily", s.fontFamily()}, {"fontSize", s.fontSize()},
        {"backgroundType", int(s.backgroundType())},
        {"backgroundImagePath", s.backgroundImagePath()},
        {"backgroundImageData", s.backgroundImageData()},
        {"gradientStops", describe(s.gradientStops())}, {"gradientType", int(s.gradientType())},
        {"gradientAngle", s.gradientAngle()},
        {"radialCenterX", s.radialCenterX()}, {"radialCenterY", s.radialCenterY()},
        {"radialRadius", s.radialRadius()},
        {"backgroundVideoPath", s.backgroundVideoPath()}, {"videoLoop", s.videoLoop()},
        {"dropShadowEnabled", s.dropShadowEnabled()},
        {"dropShadowColor", argb(s.dropShadowColor())},
        {"dropShadowOffsetX", s.dropShadowOffsetX()}, {"dropShadowOffsetY", s.dropShadowOffsetY()},
        {"dropShadowBlur", s.dropShadowBlur()},
        {"overlayEnabled", s.overlayEnabled()}, {"overlayColor", argb(s.overlayColor())},
        {"overlayBlur", s.overlayBlur()},
        {"textContainerEnabled", s.textContainerEnabled()},
        {"textContainerColor", argb(s.textContainerColor())},
        {"textContainerPadding", s.textContainerPadding()},
        {"textContainerRadius", s.textContainerRadius()},
        {"textContainerBlur", s.textContainerBlur()},
        {"textBandEnabled", s.textBandEnabled()}, {"textBandColor", argb(s.textBandColor())},
        {"textBandBlur", s.textBandBlur()},
        {"transitionType", s.transitionType()}, {"transitionDuration", s.transitionDuration()},
        {"autoAdvanceDuration", s.autoAdvanceDuration()}, {"notes", s.notes()},
        {"groupLabel", s.groupLabel()}, {"groupIndex", s.groupIndex()},
        {"hasExplicitBackground", s.hasExplicitBackground()},
        {"slideTemplate", int(s.slideTemplate())},
        {"textZones", int(s.textZones().size())},
    };
    for (int i = 0; i < s.textZones().size(); ++i) {
        const QVariantMap zone = describe(s.textZones()[i]);
        for (auto it = zone.begin(); it != zone.end(); ++it)
            map[QString("zone %1 %2").arg(i).arg(it.key())] = it.value();
    }
    return map;
}

/// Names what differs, instead of only saying that something does
QString differences(const QVariantMap& expected, const QVariantMap& actual)
{
    QStringList lines;
    QStringList keys = expected.keys() + actual.keys();
    keys.removeDuplicates();
    for (const QString& key : keys) {
        if (expected.value(key) != actual.value(key))
            lines << QString("%1: %2 became %3").arg(key, expected.value(key).toString(),
                                                    actual.value(key).toString());
    }
    return lines.join("; ");
}

#define COMPARE_SLIDES(actual, expected) \
    QCOMPARE(differences(describe(expected), describe(actual)), QString())

TextZone fullZone()
{
    TextZone zone;
    zone.id = "body";
    zone.text = "Zone \"text\"\nline two";
    zone.richText = "<b>Zone</b> text";
    zone.textColor = QColor("#112233");
    zone.fontFamily = "Georgia";
    zone.fontSize = 37;
    zone.x = 0.123;
    zone.y = 1.0 / 3;
    zone.width = 0.456;
    zone.height = 0.2;
    zone.horizontalAlignment = 0;
    zone.verticalAlignment = 2;
    zone.dropShadowColor = QColor(1, 2, 3, 40);
    zone.dropShadowOffsetX = -3;
    zone.dropShadowOffsetY = 0;
    zone.dropShadowBlur = 9;
    zone.textContainerEnabled = true;
    zone.textContainerColor = QColor(4, 5, 6, 70);
    zone.textContainerPadding = 0;
    zone.textContainerRadius = 13;
    zone.textBandEnabled = true;
    zone.textBandColor = QColor(7, 8, 9, 100);
    return zone;
}

/// Nothing left at its default, except what depends on the background type
Slide fullSlide()
{
    Slide s(QString::fromUtf8("Größe \"quoted\" \\ back\n\nשלום 🎵"), QColor("#010203"),
            QColor("#fefdfc"));
    s.setRichText("<p style=\"color:#ff0000\">red</p>");
    s.setFontFamily("Times New Roman");
    s.setFontSize(61);
    s.setDropShadowColor(QColor(10, 20, 30, 40));
    s.setDropShadowOffsetX(-5);
    s.setDropShadowOffsetY(0);
    s.setDropShadowBlur(7);
    s.setOverlayEnabled(true);
    s.setOverlayColor(QColor(11, 21, 31, 41));
    s.setOverlayBlur(12);
    s.setTextContainerEnabled(true);
    s.setTextContainerColor(QColor(12, 22, 32, 42));
    s.setTextContainerPadding(0);
    s.setTextContainerRadius(3);
    s.setTextContainerBlur(4);
    s.setTextBandEnabled(true);
    s.setTextBandColor(QColor(13, 23, 33, 43));
    s.setTextBandBlur(6);
    s.setTransitionType("slideLeft");
    s.setTransitionDuration(750);
    s.setAutoAdvanceDuration(15);
    s.setNotes("Slower\nhere");
    s.setGroupLabel("Verse 1");
    s.setGroupIndex(0);
    s.setHasExplicitBackground(false);
    s.setSlideTemplate(SlideTemplate::TitleBody);
    s.setTextZones({fullZone(), TextZone()});
    return s;
}

void setRadialGradient(Slide& s)
{
    s.setBackgroundType(Slide::Gradient);
    s.setGradientStops({GradientStop(0.1, QColor(1, 2, 3, 4)),
                        GradientStop(1.0 / 3, QColor("#abcdef")),
                        GradientStop(0.9, QColor(5, 6, 7, 0))});
    s.setGradientType(RadialGradient);
    s.setGradientAngle(0);
    s.setRadialCenterX(0.0);
    s.setRadialCenterY(0.7);
    s.setRadialRadius(1.0 / 7);
}

/// Settings of every effect chosen, then the effects switched off
Slide slideWithEffectsOff()
{
    Slide s = fullSlide();
    s.setDropShadowEnabled(false);
    s.setOverlayEnabled(false);
    s.setTextContainerEnabled(false);
    s.setTextBandEnabled(false);
    TextZone zone = fullZone();
    zone.dropShadowEnabled = false;
    zone.textContainerEnabled = false;
    zone.textBandEnabled = false;
    s.setTextZones({zone});
    return s;
}

SlideStyle fullStyle()
{
    Slide s = fullSlide();
    setRadialGradient(s);
    return SlideStyle::fromSlide(s);
}

std::unique_ptr<Presentation> reopened(const Presentation& presentation)
{
    return std::unique_ptr<Presentation>(Presentation::fromJson(
        throughFile(presentation.toJson()), nullptr, nullptr, nullptr));
}

} // namespace

class SlideJsonTest : public QObject {
    Q_OBJECT

private slots:
    void init() { wipeStorage(); }

    // === Slides ===

    void everyFieldSurvives_data()
    {
        QTest::addColumn<Slide>("slide");

        QTest::newRow("new slide") << Slide();
        QTest::newRow("solid color") << fullSlide();

        Slide radial = fullSlide();
        setRadialGradient(radial);
        QTest::newRow("radial gradient") << radial;

        Slide linear = fullSlide();
        linear.setBackgroundType(Slide::Gradient);
        linear.setGradientStops({GradientStop(0.25, Qt::red), GradientStop(0.75, Qt::green)});
        linear.setGradientAngle(0);
        QTest::newRow("linear gradient") << linear;

        // Two stops at one place make a hard edge: their order matters
        Slide edge = linear;
        edge.setGradientStops({GradientStop(0, Qt::red), GradientStop(0.5, Qt::green),
                               GradientStop(0.5, Qt::blue), GradientStop(1, Qt::white)});
        QTest::newRow("gradient with a hard edge") << edge;

        Slide image = fullSlide();
        image.setBackgroundType(Slide::Image);
        image.setBackgroundImagePath(QString::fromUtf8("C:\\Bilder\\Größe.jpg"));
        image.setBackgroundImageData(QByteArray("\x00\xff\n\x80 picture", 12));
        QTest::newRow("image") << image;

        Slide video = fullSlide();
        video.setBackgroundType(Slide::Video);
        video.setBackgroundVideoPath("/videos/sea.mp4");
        video.setVideoLoop(false);
        QTest::newRow("video") << video;

        for (SlideTemplate type : {SlideTemplate::Blank, SlideTemplate::Title,
                                   SlideTemplate::TitleBody, SlideTemplate::Scripture}) {
            Slide slide("text");
            slide.setSlideTemplate(type);
            slide.setTextZones(Slide::createTemplateZones(type));
            QTest::addRow("template %d", int(type)) << slide;
        }

        // Zero is not the same as "use the default"
        Slide instant("text");
        instant.setTransitionDuration(0);
        QTest::newRow("instant transition") << instant;
    }
    void everyFieldSurvives()
    {
        QFETCH(Slide, slide);
        COMPARE_SLIDES(reopened(slide), slide);
    }

    /// Guards the test above: a field still at its default would pass even if
    /// it were never saved
    void testSlidesDifferFromDefaults()
    {
        Slide gradient = fullSlide();
        setRadialGradient(gradient);
        const QVariantMap defaults = describe(Slide());
        const QVariantMap full = describe(gradient);
        // Covered by rows of their own
        const QStringList other{"backgroundImagePath", "backgroundImageData",
                                "backgroundVideoPath", "videoLoop", "dropShadowEnabled"};
        for (auto it = defaults.begin(); it != defaults.end(); ++it) {
            if (!other.contains(it.key()))
                QVERIFY2(full.value(it.key()) != it.value(), qPrintable(it.key()));
        }
        const QVariantMap zone = describe(fullZone());
        const QVariantMap zoneDefaults = describe(TextZone());
        for (auto it = zone.begin(); it != zone.end(); ++it) {
            if (it.key() != "dropShadowEnabled")
                QVERIFY2(zoneDefaults.value(it.key()) != it.value(), qPrintable(it.key()));
        }
    }

    /// Switching an effect off for a week must not cost its settings
    void settingsOfEffectsThatAreOffSurvive()
    {
        const Slide slide = slideWithEffectsOff();
        COMPARE_SLIDES(reopened(slide), slide);
    }

    // === Older and damaged files ===

    void missingFieldsGetDefaults()
    {
        COMPARE_SLIDES(Slide::fromJson(QJsonObject()), Slide());

        Slide zone;
        zone.setTextZones({TextZone()});
        COMPARE_SLIDES(Slide::fromJson({{"textZones", QJsonArray{QJsonObject()}}}), zone);
    }

    void firstVersionOpens()
    {
        const QByteArray file = R"({
            "version": "1.0", "title": "Sunday", "currentSlideIndex": 1,
            "slides": [
                {"text": "Welcome", "backgroundColor": "#112233", "textColor": "#ffff00",
                 "fontFamily": "Georgia", "fontSize": 60},
                {"text": "Bye"}
            ]})";
        const std::unique_ptr<Presentation> presentation(Presentation::fromJson(
            QJsonDocument::fromJson(file).object(), nullptr, nullptr, nullptr));

        QCOMPARE(presentation->title(), QString("Sunday"));
        QCOMPARE(presentation->totalSlideCount(), 2);
        QCOMPARE(presentation->currentSlideIndex(), 1);
        Slide welcome("Welcome", QColor("#112233"), QColor("#ffff00"));
        welcome.setFontFamily("Georgia");
        welcome.setFontSize(60);
        COMPARE_SLIDES(presentation->slideAt(0), welcome);
        COMPARE_SLIDES(presentation->slideAt(1), Slide("Bye"));
    }

    void gradientsWithTwoColorsOpen()
    {
        // Missing is normal in old files, and must not fill the log
        QTest::failOnWarning();
        const QJsonObject json{{"backgroundType", "gradient"}, {"gradientStartColor", "#ff0000"},
                               {"gradientEndColor", "#00ff00"}, {"gradientAngle", 90}};
        const QString expected = describe({GradientStop(0, QColor("#ff0000")),
                                           GradientStop(1, QColor("#00ff00"))});

        const Slide slide = Slide::fromJson(json);
        QCOMPARE(describe(slide.gradientStops()), expected);
        QCOMPARE(slide.gradientAngle(), 90);
        QCOMPARE(slide.gradientType(), LinearGradient);

        const std::unique_ptr<SlideGroupItem> item(SlideGroupItem::fromJson(
            {{"type", "slideGroup"}, {"style", json}, {"slideStyles", QJsonObject{{"0", json}}}}));
        QCOMPARE(describe(item->itemStyle().gradientStops), expected);
        QCOMPARE(describe(item->slideStyleOverrides()[0].gradientStops), expected);
    }

    /// An invalid color is drawn black: black text on a black screen
    void unreadableValuesGetDefaults()
    {
        QJsonObject json;
        for (const char* key : {"backgroundColor", "textColor", "dropShadowColor", "overlayColor",
                                "textContainerColor", "textBandColor"})
            json[key] = "no color";
        for (const char* key : {"text", "transitionType", "transitionDuration", "notes",
                                "groupLabel", "groupIndex", "autoAdvanceDuration"})
            json[key] = QJsonValue::Null;
        json["fontSize"] = 0;

        COMPARE_SLIDES(Slide::fromJson(json), Slide());

        QJsonObject withZone;
        withZone["textZones"] = QJsonArray{json};
        Slide zone;
        zone.setTextZones({TextZone()});
        COMPARE_SLIDES(Slide::fromJson(withZone), zone);

        const std::unique_ptr<SlideGroupItem> item(SlideGroupItem::fromJson(
            {{"type", "slideGroup"}, {"style", json}, {"slideStyles", QJsonObject{{"0", json}}}}));
        QVERIFY(item->itemStyle() == SlideStyle());
        QVERIFY(item->slideStyleOverrides()[0] == SlideStyle());
    }

    // === Where slides are kept ===

    void presentationKeepsSlides()
    {
        Slide gradient = fullSlide();
        setRadialGradient(gradient);
        Presentation presentation;
        presentation.addItem(new CustomSlideItem(gradient));
        auto* group = new SlideGroupItem("Group", {fullSlide(), slideWithEffectsOff()});
        group->setDefaultAutoAdvanceDuration(20);
        presentation.addItem(group);

        const auto copy = reopened(presentation);
        QCOMPARE(copy->totalSlideCount(), 3);
        for (int i = 0; i < 3; ++i)
            COMPARE_SLIDES(copy->slideAt(i), presentation.slideAt(i));
        QCOMPARE(copy->itemAt(1)->defaultAutoAdvanceDuration(), 20);
        QCOMPARE(copy->itemAt(1)->displayName(), QString("Group"));
        QCOMPARE(copy->itemAt(1)->uuid(), group->uuid());
    }

    void stylesSurvive_data()
    {
        QTest::addColumn<int>("type");
        QTest::newRow("solid color") << int(Slide::SolidColor);
        QTest::newRow("gradient") << int(Slide::Gradient);
        QTest::newRow("image") << int(Slide::Image);
        QTest::newRow("video") << int(Slide::Video);
    }
    void stylesSurvive()
    {
        QFETCH(int, type);
        SlideStyle style = fullStyle();
        style.backgroundType = Slide::BackgroundType(type);
        style.backgroundImagePath = "/pictures/one.jpg";
        style.backgroundImageData = "picture";
        style.backgroundVideoPath = "/videos/sea.mp4";
        style.videoLoop = false;
        SlideStyle other = style;
        other.fontSize = 33;
        other.dropShadowEnabled = other.overlayEnabled = false;
        other.textContainerEnabled = other.textBandEnabled = false;

        // What the audience sees is what counts, not the unused fields
        SlideGroupItem item("Group", {Slide("one"), Slide("two")});
        item.setItemStyle(style);
        item.setSlideStyleOverride(1, other);
        const std::unique_ptr<SlideGroupItem> copy(
            SlideGroupItem::fromJson(throughFile(item.toJson())));

        QVERIFY(copy->hasCustomStyle());
        QVERIFY(copy->hasSlideStyleOverride(1));
        COMPARE_SLIDES(copy->cachedSlides()[0], item.cachedSlides()[0]);
        COMPARE_SLIDES(copy->cachedSlides()[1], item.cachedSlides()[1]);
        QCOMPARE(copy->cachedSlides()[1].fontSize(), 33);
    }

    void slideGroupLibraryKeepsSlides()
    {
        LibrarySlideGroup group;
        group.name = "Welcome";
        group.slides = {fullSlide(), slideWithEffectsOff()};
        const LibrarySlideGroup copy = LibrarySlideGroup::fromJson(throughFile(group.toJson()));

        QCOMPARE(copy.name, group.name);
        QCOMPARE(copy.slides.size(), 2);
        COMPARE_SLIDES(copy.slides[0], group.slides[0]);
        COMPARE_SLIDES(copy.slides[1], group.slides[1]);
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    isolateStorage();
    SlideJsonTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "SlideJsonTest.moc"
