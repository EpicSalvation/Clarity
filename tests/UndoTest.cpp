// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Undo must not copy every picture at every edit.
 *
 * With 30 picture slides, each edit cost 62 MB and a tenth of a second, so 50
 * steps took about 3 GB.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Core/CustomSlideItem.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"
#include "Core/SlideGroupItem.h"
#include "Core/SongItem.h"
#include "Core/SongLibrary.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

using namespace Clarity;
using namespace TestSupport;

namespace {

QByteArray picture(int size = 1000)
{
    QByteArray data(size, Qt::Uninitialized);
    for (char& byte : data)
        byte = char(QRandomGenerator::global()->generate());
    return data;
}

Slide pictureSlide(const QByteArray& data)
{
    Slide slide("text", Qt::blue, Qt::white);
    slide.setBackgroundType(Slide::Image);
    slide.setBackgroundImagePath("/pictures/one.jpg");
    slide.setBackgroundImageData(data);
    return slide;
}

SlideStyle pictureStyle(const QByteArray& data)
{
    SlideStyle style;
    style.backgroundType = Slide::Image;
    style.backgroundImagePath = "/pictures/style.jpg";
    style.backgroundImageData = data;
    return style;
}

/// In MB; 0 where this can't be measured this way
int memoryInUse()
{
    const QList<QByteArray> fields = readFile("/proc/self/statm").split(' ');
    return fields.size() > 1 ? fields[1].toLongLong() * 4096 / 1000000 : 0;
}

class Editor {
public:
    Editor()
    {
        press("newPresentation");
        model = window.findChild<PresentationModel*>();
    }
    void press(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection));
    }
    /// What every command does before it changes something
    void beforeEdit() { emit model->aboutToMutate("Edit"); }

    /// As it would be saved, without what differs each time
    QByteArray saved() const
    {
        QJsonObject json = model->presentationToJson();
        for (const char* key : {"createdDate", "modifiedDate", "currentSlideIndex"})
            json.remove(QLatin1String(key));
        return QJsonDocument(json).toJson();
    }

    ControlWindow window;
    PresentationModel* model;
};

} // namespace

class UndoTest : public QObject {
    Q_OBJECT

private slots:
    void init() { wipeStorage(); }

    void manyEditsWithManyPictures()
    {
        Editor editor;
        for (int i = 0; i < 30; ++i)
            editor.model->insertItem(i, new CustomSlideItem(pictureSlide(picture(700000))));

        const int before = memoryInUse();
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 50; ++i)
            editor.beforeEdit();
        const int milliseconds = timer.elapsed() / 50;
        const int megabytes = memoryInUse() - before;
        qInfo("50 edits: %d MB, %d ms each", megabytes, milliseconds);
        QVERIFY2(milliseconds < 20, qPrintable(QString::number(milliseconds) + " ms"));
        if (before == 0)
            QSKIP("Memory can only be measured on Linux");
        QVERIFY2(megabytes < 50, qPrintable(QString::number(megabytes) + " MB"));
    }

    // A picture can be in a slide, or the background of a group, a song or one
    // slide of a song. None may get lost on the way.
    void everyPictureComesBack()
    {
        Editor editor;
        editor.model->insertItem(0, new CustomSlideItem(pictureSlide(picture())));
        auto* group = new SlideGroupItem("Group", {pictureSlide(picture()), pictureSlide(picture())});
        group->setItemStyle(pictureStyle(picture()));
        editor.model->insertItem(1, group);
        Song song;
        song.setTitle("Song");
        song.addSection({"verse", "Verse 1", "text"});
        auto* library = editor.window.findChild<SongLibrary*>();
        auto* item = new SongItem(library->addSong(song), library);
        item->setItemStyle(pictureStyle(picture()));
        item->setSlideStyleOverride(1, pictureStyle(picture()));
        editor.model->insertItem(2, item);

        const QByteArray first = editor.saved();
        QCOMPARE(first.count("\"backgroundImageData\""), 6);
        editor.beforeEdit();
        editor.model->updateSlide(0, pictureSlide(picture()));   // another picture
        editor.beforeEdit();
        editor.model->presentation()->removeItem(1);
        const QByteArray last = editor.saved();
        QVERIFY(first != last);

        for (int round = 0; round < 2; ++round) {
            editor.press("onUndo");
            editor.press("onUndo");
            QCOMPARE(editor.saved(), first);
            editor.press("onRedo");
            editor.press("onRedo");
            QCOMPARE(editor.saved(), last);
        }
    }

    void undoDoesNotCopyPictures()
    {
        Editor editor;
        const QByteArray data = picture();
        editor.model->insertItem(0, new CustomSlideItem(pictureSlide(data)));
        editor.beforeEdit();
        editor.model->updateSlide(0, Slide("other", Qt::blue, Qt::white));
        editor.press("onUndo");
        const QByteArray restored = editor.model->presentation()->slideAt(0).backgroundImageData();
        QCOMPARE(restored, data);
        QVERIFY(restored.constData() == data.constData());
    }

    void picturesAreFreedWithTheirLastStep()
    {
        Editor editor;
        QByteArray data = picture();
        editor.model->insertItem(0, new CustomSlideItem(pictureSlide(data)));
        editor.beforeEdit();
        editor.model->presentation()->removeItem(0);
        QTest::qWait(20);
        for (int i = 0; i < 50; ++i)   // the oldest step is dropped
            editor.beforeEdit();
        QTest::qWait(20);
        QVERIFY(data.isDetached());    // nobody else has it any more
    }
};

int main(int argc, char* argv[])
{
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QTemporaryDir runtimeDir;   // the IPC socket goes here, not where a real Clarity listens
    qputenv("XDG_RUNTIME_DIR", runtimeDir.path().toLocal8Bit());
    qputenv("TMPDIR", runtimeDir.path().toLocal8Bit());
    QApplication app(argc, argv);
    isolateStorage();
    {
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
    }
    UndoTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "UndoTest.moc"
