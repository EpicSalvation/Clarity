// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Black screen, white screen, clear text and clear background.
 *
 * These are what an operator reaches for when the wrong thing is on screen, so
 * the screen must always match what the control window claims. The real control
 * window drives the real output rendering here, and the tests compare what is
 * actually drawn.
 */

#include "Control/ControlWindow.h"
#include "Control/LivePreviewWidget.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"
#include "Output/OutputDisplay.h"
#include "TestSupport.h"

#include <QApplication>
#include <QFontDatabase>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// A control window with an output display, both in this process.
class Service
{
public:
    Service()
    {
        view.rootContext()->setContextProperty("displayController", &output);
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.setSource(QUrl("qrc:/qml/OutputDisplayContent.qml"));
        view.resize(320, 180);
        view.show();
        control.show();
        press("newPresentation");
        waitForOutput();
        addSlide(slide("First"));
        addSlide(slide("Second"));
        next();
    }

    static Slide slide(const QString& text)
    {
        Slide slide(text, Qt::blue, Qt::white);
        slide.setFontSize(200);   // the screen is small, and text is scaled to it
        return slide;
    }
    void addSlide(const Slide& slide) { control.findChild<PresentationModel*>()->addSlide(slide); }

    void press(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(&control, slot, Qt::DirectConnection));
    }

    /// Advance and wait until the fade is over
    void next()
    {
        press("onNextSlide");
        settle();
    }

    /// Advance and return in the middle of the fade
    void nextWithoutWaiting()
    {
        press("onNextSlide");
        QTRY_VERIFY(fading());
        QTest::qWait(100);
        QVERIFY(fading());
    }

    /// What the audience sees once everything has come to rest
    QImage screen()
    {
        settle();
        return view.grabWindow();
    }
    QImage preview()
    {
        return control.findChild<LivePreviewWidget*>()->grab().toImage();
    }

    ControlWindow control;

private:
    bool fading() const { return view.rootObject()->property("transitioning").toBool(); }
    void settle()
    {
        // Messages arrive in order, so once this one is in, all earlier ones are
        QSignalSpy received(output.ipcClient(), &IpcClient::messageReceived);
        control.findChild<IpcServer*>()->sendToClientType("output", {{"type", "testMarker"}});
        const auto markerArrived = [&received] {
            for (const auto& arguments : received)
                if (arguments.first().toJsonObject()["type"] == "testMarker")
                    return true;
            return false;
        };
        QTRY_VERIFY(markerArrived());
        QTRY_VERIFY(!fading());
        QTest::qWait(50);
    }
    void waitForOutput()
    {
        QTRY_VERIFY(control.findChild<IpcServer*>()->hasClientType("output"));
        QTest::qWait(200);   // the first slide is sent with a delay
    }

    OutputDisplay output;
    QQuickView view;
};

const QList<QByteArray> OVERRIDES{"blackScreen", "whiteScreen", "clearText", "clearBackground"};

/// Equal to the eye. The renderer may leave a fade one step short of full
/// color (254 instead of 255), so exact comparison fails now and then.
bool looksLike(const QColor& a, const QColor& b)
{
    return qAbs(a.red() - b.red()) <= 3 && qAbs(a.green() - b.green()) <= 3
        && qAbs(a.blue() - b.blue()) <= 3;
}

bool looksLike(const QImage& a, const QImage& b)
{
    if (a.size() != b.size())
        return false;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (!looksLike(a.pixelColor(x, y), b.pixelColor(x, y)))
                return false;
    return true;
}

bool isOnly(const QImage& image, const QColor& color)
{
    QImage plain(image.size(), QImage::Format_RGB32);
    plain.fill(color);
    return looksLike(image, plain);
}

} // namespace

class ScreenOverrideTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
#ifdef Q_OS_WIN
        // Without a font, letters are boxes with lines too thin for a small screen
        QVERIFY(QFontDatabase::addApplicationFont(qEnvironmentVariable("SystemRoot") + "/Fonts/arial.ttf") >= 0);
#endif
    }
    void init() { wipeStorage(); }

    // Pins down what each one looks like; the other tests compare with this
    void eachOneShowsWhatItSays()
    {
        Service service;
        const QImage slide = service.screen();
        QVERIFY(!isOnly(slide, Qt::blue));                  // the text is there

        service.press("blackScreen");
        QVERIFY(isOnly(service.screen(), Qt::black));
        service.press("blackScreen");
        QVERIFY(looksLike(service.screen(), slide));

        service.press("whiteScreen");
        QVERIFY(isOnly(service.screen(), Qt::white));
        service.press("whiteScreen");
        QVERIFY(looksLike(service.screen(), slide));

        service.press("clearText");
        QVERIFY(isOnly(service.screen(), Qt::blue));
        service.press("clearText");
        QVERIFY(looksLike(service.screen(), slide));

        service.press("clearBackground");
        const QImage textOnly = service.screen();
        QVERIFY(looksLike(textOnly.pixelColor(0, 0), QColor(Qt::black)));
        QVERIFY(!isOnly(textOnly, Qt::black));
        service.press("clearBackground");
        QVERIFY(looksLike(service.screen(), slide));
    }

    void worksDuringAFade_data()
    {
        QTest::addColumn<QByteArray>("override");
        for (const QByteArray& override : OVERRIDES)
            QTest::newRow(override) << override;
    }
    void worksDuringAFade()
    {
        QFETCH(QByteArray, override);
        QImage expected;
        {
            Service service;
            service.next();
            service.press(override);
            expected = service.screen();
        }
        Service service;
        service.nextWithoutWaiting();
        service.press(override);
        QVERIFY(looksLike(service.screen(), expected));
    }

    // A slide set to "cut" is shown the same way, and was lost the same way
    void cutSlideDuringAFadeIsShown()
    {
        Service service;
        Slide cut("", Qt::green, Qt::white);
        cut.setTransitionType("cut");
        service.addSlide(cut);
        service.nextWithoutWaiting();
        service.next();
        QVERIFY(isOnly(service.screen(), Qt::green));
    }

    void switchingFromOneToAnother_data()
    {
        QTest::addColumn<QByteArray>("from");
        QTest::addColumn<QByteArray>("to");
        for (const QByteArray& from : OVERRIDES)
            for (const QByteArray& to : OVERRIDES)
                if (from != to)
                    QTest::newRow(from + " to " + to) << from << to;
    }
    void switchingFromOneToAnother()
    {
        QFETCH(QByteArray, from);
        QFETCH(QByteArray, to);
        Service service;
        service.press(to);
        const QImage expected = service.screen();
        const QImage expectedPreview = service.preview();
        service.press(to);

        service.press(from);
        service.screen();
        service.press(to);

        QVERIFY(looksLike(service.screen(), expected));
        QVERIFY(looksLike(service.preview(), expectedPreview));
    }

    // Musicians keep their view of the slide unless the screen is blacked out
    void confidenceMonitorReturnsAfterABlackout()
    {
        Service service;
        IpcClient confidence("confidence");
        QSignalSpy received(&confidence, &IpcClient::messageReceived);
        confidence.connectToServer();
        QTRY_VERIFY(!received.isEmpty());
        const auto last = [&received] {
            // Skipping auto-advance updates, which don't affect the slide
            for (int i = received.size() - 1; i >= 0; --i) {
                const QString type = received[i].first().toJsonObject()["type"].toString();
                if (type != "autoAdvanceState")
                    return type;
            }
            return QString();
        };
        service.press("blackScreen");
        QTRY_COMPARE(last(), QString("clearOutput"));
        service.press("clearText");
        QTRY_COMPARE(last(), QString("confidenceData"));
    }

    // Scripture with red letters and template slides keep their text elsewhere
    void previewHidesEveryKindOfText_data()
    {
        QTest::addColumn<Slide>("slide");
        Slide rich = Service::slide("Text");
        rich.setRichText("<b>Text</b>");
        QTest::newRow("rich text") << rich;
        Slide zones = Service::slide("");
        QList<TextZone> list = Slide::createTemplateZones(SlideTemplate::TitleBody);
        for (TextZone& zone : list)
            zone.text = "Text";
        zones.setTextZones(list);
        QTest::newRow("template") << zones;
    }
    void previewHidesEveryKindOfText()
    {
        QFETCH(Slide, slide);
        Service service;
        service.press("clearText");
        const QImage expected = service.preview();
        service.press("clearText");
        service.next();                         // past "Second"
        service.addSlide(slide);
        service.next();

        service.press("clearText");

        QVERIFY(isOnly(service.screen(), Qt::blue));
        QVERIFY(looksLike(service.preview(), expected));
    }
};

int main(int argc, char* argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    // Draws without a graphics card. Blur and soft shadows are left out.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);

    // Private temp folder for the IPC socket (see ControlWindowDataSafetyTest)
    QTemporaryDir temp;
    qputenv("TMPDIR", temp.path().toLocal8Bit());

    QApplication app(argc, argv);
    isolateStorage();
    {
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
    }
    ScreenOverrideTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "ScreenOverrideTest.moc"
