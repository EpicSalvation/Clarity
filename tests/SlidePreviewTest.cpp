// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Thumbnails must look like the slide on the output.
 *
 * WHY: small thumbnails used a larger font than the slide would have, so lines
 * were broken where the congregation doesn't see a break.
 */

#include "TestSupport.h"

#include "Core/Slide.h"
#include "Core/SlidePreviewRenderer.h"

#include <QFontDatabase>
#include <QtTest/QtTest>

using namespace Clarity;

namespace {

/// The platform the tests run on has no fonts on Windows. It draws a box for each
/// letter, and nothing at all in a small preview. Loads the font slides use.
void loadArial()
{
#ifdef Q_OS_WIN
    const QString file = qEnvironmentVariable("SystemRoot") + "/Fonts/arial.ttf";
    QVERIFY(QFontDatabase::addApplicationFont(file) >= 0);
#endif
}

/// Where the text is, as fractions of the picture
QRectF textArea(const QPixmap& picture)
{
    const QImage image = picture.toImage();
    QRect area;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.pixelColor(x, y).lightness() > 30)
                area |= QRect(x, y, 1, 1);
    return {double(area.x()) / image.width(), double(area.y()) / image.height(),
            double(area.width()) / image.width(), double(area.height()) / image.height()};
}

} // namespace

class SlidePreviewTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        TestSupport::isolateStorage();
        loadArial();
    }

    void everySizeHasTheSameLayout_data()
    {
        // Fits on one line of the output
        const QString line = "Amazing grace how sweet the sound";
        QTest::addColumn<Slide>("slide");

        Slide plain(line, Qt::black, Qt::white);
        plain.setDropShadowEnabled(false);
        QTest::newRow("plain") << plain;

        Slide rich = plain;
        rich.setRichText("Amazing grace <b>how sweet</b> the sound");
        QTest::newRow("rich") << rich;

        Slide zones = plain;
        TextZone zone;
        zone.text = line;
        zone.x = 0.1;
        zone.y = 0.3;
        zone.width = 0.8;
        zone.height = 0.4;
        zone.fontSize = 48;
        zone.textColor = Qt::white;
        zone.dropShadowEnabled = false;
        zones.setTextZones({zone});
        QTest::newRow("zone") << zones;
    }
    void everySizeHasTheSameLayout()
    {
        QFETCH(Slide, slide);
        const QRectF large = textArea(SlidePreviewRenderer::render(slide, {1920, 1080}));
        QVERIFY2(large.height() < 0.06, "the line was broken on the output already");
        for (const QSize size : {QSize(160, 90), QSize(320, 180), QSize(640, 360)}) {
            const QRectF area = textArea(SlidePreviewRenderer::render(slide, size));
            const QByteArray found = QString("%1: %2 x %3 instead of %4 x %5").arg(size.width())
                .arg(area.width()).arg(area.height()).arg(large.width()).arg(large.height()).toUtf8();
            QVERIFY2(qAbs(area.width() - large.width()) < 0.03, found);
            QVERIFY2(qAbs(area.height() - large.height()) < 0.03, found);
            QVERIFY2(qAbs(area.center().y() - large.center().y()) < 0.02, found);
        }
    }

    void sharpOnHighResolutionScreens()
    {
        SlidePreviewRenderer::RenderOptions options;
        options.devicePixelRatio = 2;
        const QPixmap picture =
            SlidePreviewRenderer::render(Slide("Text", Qt::black, Qt::white), {160, 90}, options);
        QCOMPARE(picture.size(), QSize(320, 180));
        QCOMPARE(picture.deviceIndependentSize(), QSizeF(160, 90));
    }
};

QTEST_MAIN(SlidePreviewTest)
#include "SlidePreviewTest.moc"
