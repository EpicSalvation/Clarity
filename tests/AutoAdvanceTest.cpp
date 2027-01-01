// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Slides that advance by themselves.
 *
 * It must only happen while somebody can see it, and the operator and the
 * confidence monitor must see it coming. The control window is the real one;
 * the displays are bare connections.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Core/SettingsManager.h"
#include "Core/AutoAdvanceTimer.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/ItemListModel.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/ScriptureItem.h"
#include "Core/SlideGroupItem.h"
#include "Core/SlideGroupLibrary.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>
#include <QTimer>

#include <functional>
#include <memory>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// The countdown ticks once a second. After this long, a slide of one second
/// has surely advanced if it was going to.
constexpr int TOO_LATE_MS = 1700;

class Display
{
public:
    explicit Display(const QString& type) : client(type), received(&client, &IpcClient::messageReceived)
    {
        client.connectToServer();
    }
    ~Display()
    {
        // Closed, not crashed: the control app would start it again
        if (client.isConnected())
            client.sendMessage({{"type", "closing"}});
    }
    void setVisible(bool visible)
    {
        QWidget* window = nullptr;
        for (QWidget* widget : QApplication::topLevelWidgets())
            if (qobject_cast<ControlWindow*>(widget))
                window = widget;
        QVERIFY(window);
        sendAndWait(client, *window, {{"type", "screenStatus"}, {"clientType", client.clientType()},
                                     {"available", true}, {"visible", visible}});
        QTest::qWait(50);
    }
    /// The last countdown it was told about
    QJsonObject countdown() const
    {
        for (int i = received.count() - 1; i >= 0; --i) {
            const QJsonObject message = received.at(i).first().toJsonObject();
            if (message["type"] == "autoAdvanceState")
                return message;
        }
        return {};
    }
    IpcClient client;
    QSignalSpy received;
};

/// Slides with the given durations in seconds, after an untimed first one
class Service
{
public:
    explicit Service(const QList<int>& durations, const QString& displayType = "output")
    {
        window.show();
        press("newPresentation");
        model = window.findChild<PresentationModel*>();
        timer = window.findChild<AutoAdvanceTimer*>();
        for (int seconds : durations) {
            Slide slide(QString("%1 seconds").arg(seconds), Qt::blue, Qt::white);
            slide.setAutoAdvanceDuration(seconds);
            model->addSlide(slide);
        }
        if (!displayType.isEmpty())
            connectDisplay(displayType);
    }
    void connectDisplay(const QString& type)
    {
        display = std::make_unique<Display>(type);
        QTRY_VERIFY(window.findChild<IpcServer*>()->hasClientType(type));
        QTest::qWait(200);   // the slide is sent with a delay
    }
    void press(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(&window, slot, Qt::DirectConnection));
    }
    void view(int item)
    {
        const QModelIndex index = window.findChild<ItemListModel*>()->index(item);
        QVERIFY(QMetaObject::invokeMethod(&window, "onItemClicked", Qt::DirectConnection,
                                          Q_ARG(QModelIndex, index)));
        QCOMPARE(model->presentation()->viewedItemIndex(), item);
    }
    /// Runs a command that opens a dialog, and does something with the dialog
    void inDialog(const char* slot, const std::function<void(QDialog*)>& react)
    {
        bool opened = false;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                poll.stop();
                opened = true;
                react(dialog);
                if (dialog->isVisible())   // a failed check must not hang the test
                    dialog->reject();
            }
        });
        poll.start(10);
        press(slot);
        QVERIFY(opened);
    }
    void setGroupTime(int seconds, QString* question = nullptr)
    {
        inDialog("onSetGroupAutoAdvance", [=](QDialog* dialog) {
            auto* input = qobject_cast<QInputDialog*>(dialog);
            QVERIFY(input);
            if (question)
                *question = input->labelText();
            input->setIntValue(seconds);
            input->accept();
        });
    }
    int groupTime(int item) const
    {
        return model->presentation()->itemAt(item)->defaultAutoAdvanceDuration();
    }
    int live() const { return model->presentation()->currentSlideIndex(); }

    ControlWindow window;
    PresentationModel* model = nullptr;
    AutoAdvanceTimer* timer = nullptr;
    std::unique_ptr<Display> display;
};

} // namespace

class AutoAdvanceTest : public QObject {
    Q_OBJECT

private slots:
    void init() { wipeStorage(); }

    // === The countdown itself ===

    void countdownExpiresOnce()
    {
        AutoAdvanceTimer timer;
        QSignalSpy expired(&timer, &AutoAdvanceTimer::expired);
        QSignalSpy ticks(&timer, &AutoAdvanceTimer::tick);
        timer.startCountdown(2);
        QVERIFY(timer.isRunning());
        QTRY_COMPARE(expired.count(), 1);
        QCOMPARE(ticks.count(), 3);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(ticks[i][0].toInt(), 2 - i);
        QVERIFY(!timer.isActive());
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(expired.count(), 1);
    }

    void pauseKeepsTheRemainingTime()
    {
        AutoAdvanceTimer timer;
        QSignalSpy expired(&timer, &AutoAdvanceTimer::expired);
        timer.startCountdown(2);
        QTRY_COMPARE(timer.remainingSeconds(), 1);
        timer.togglePause();
        QVERIFY(timer.isPaused());
        QVERIFY(timer.isActive());
        QVERIFY(!timer.isRunning());
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(timer.remainingSeconds(), 1);
        QCOMPARE(expired.count(), 0);
        timer.togglePause();
        QTRY_COMPARE(expired.count(), 1);
    }

    void nothingToPause()
    {
        AutoAdvanceTimer timer;
        timer.togglePause();
        QVERIFY(!timer.isPaused());
        for (int seconds : {0, -5}) {
            timer.startCountdown(5);
            timer.startCountdown(seconds);
            QVERIFY(!timer.isActive());
        }
        timer.startCountdown(5);
        timer.pause();
        timer.stop();
        timer.resume();
        QVERIFY(!timer.isActive());
        QVERIFY(!timer.isPaused());
    }

    // === In a service ===

    void timedSlidesFollowEachOther()
    {
        Service service({1, 1, 0, 0});
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(service.live(), 0);   // the first has no time
        service.press("onNextSlide");
        QTRY_COMPARE(service.live(), 3);
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(service.live(), 3);
    }

    void lastSlideStays()
    {
        Service service({1});
        Display confidence("confidence");
        QTRY_VERIFY(service.window.findChild<IpcServer*>()->hasClientType("confidence"));
        service.press("onNextSlide");
        QTRY_VERIFY(confidence.countdown()["active"].toBool());
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(service.live(), 1);
        QVERIFY(!service.timer->isActive());
        QVERIFY(!confidence.countdown()["active"].toBool());
    }

    void changingSlidesStartsAgain()
    {
        Service service({3, 3});
        service.press("onNextSlide");
        QTRY_COMPARE(service.timer->remainingSeconds(), 2);
        service.press("onNextSlide");
        QCOMPARE(service.timer->remainingSeconds(), 3);
        service.press("gotoFirstSlide");
        QVERIFY(!service.timer->isActive());
    }

    void groupHasATimeForAllItsSlides()
    {
        Service service({});
        Slide own("own time");
        own.setAutoAdvanceDuration(7);
        auto* group = new SlideGroupItem("Group", {Slide("one"), own});
        group->setDefaultAutoAdvanceDuration(4);
        service.model->insertItem(1, group);
        service.press("onNextSlide");
        QCOMPARE(service.timer->totalDuration(), 4);
        service.press("onNextSlide");
        QCOMPARE(service.timer->totalDuration(), 7);
    }

    void nothingAdvancesUnseen_data()
    {
        QTest::addColumn<QByteArray>("how");
        for (const char* how : {"blackScreen", "whiteScreen", "clearText", "clearBackground",
                                "hidden", "gone"})
            QTest::newRow(how) << QByteArray(how);
    }
    void nothingAdvancesUnseen()
    {
        QFETCH(QByteArray, how);
        Service service({1, 0});
        service.press("onNextSlide");
        QVERIFY(service.timer->isRunning());

        if (how == "hidden")
            service.display->setVisible(false);
        else if (how == "gone")
            service.display.reset();
        else
            service.press(how);
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(service.live(), 1);
        QVERIFY(!service.timer->isActive());

        // Seen again, for its whole time
        if (how == "hidden")
            service.display->setVisible(true);
        else if (how == "gone")
            service.connectDisplay("output");
        else
            service.press(how);
        QTRY_VERIFY(service.timer->isRunning());
        QTRY_COMPARE(service.live(), 2);
    }

    void withoutADisplayNothingAdvances()
    {
        Service service({1, 0}, {});
        service.press("onNextSlide");
        QTest::qWait(TOO_LATE_MS);
        QCOMPARE(service.live(), 1);
    }

    void streamAloneAdvances()
    {
        Service service({1, 0}, "ndi");
        service.press("onNextSlide");
        QTRY_COMPARE(service.live(), 2);
    }

    void streamGoesOnWithoutTheOutput()
    {
        Service service({3, 0}, "ndi");
        service.press("onNextSlide");
        QTRY_COMPARE(service.timer->remainingSeconds(), 2);
        {
            Display output("output");
            QTest::qWait(200);
            QVERIFY(service.timer->remainingSeconds() <= 2);   // not started again
            output.setVisible(false);
            QVERIFY(service.timer->isRunning());
        }
        QTest::qWait(50);
        QVERIFY(service.timer->isRunning());
        service.display.reset();
        QTRY_VERIFY(!service.timer->isActive());
    }

    void deletedSlideDoesNotAdvance()
    {
        Service service({1, 0, 0});
        service.press("onNextSlide");
        service.model->presentation()->removeItem(1);
        QTest::qWait(TOO_LATE_MS);
        QVERIFY(service.model->presentation()->currentSlideRemoved());
        QVERIFY(!service.timer->isActive());
    }

    void timeCanBeChangedWhileLive()
    {
        Service service({60, 0});
        service.press("onNextSlide");
        Slide slide = service.model->presentation()->slideAt(1);
        slide.setAutoAdvanceDuration(0);
        service.model->presentation()->updateSlide(1, slide);
        QTRY_VERIFY(!service.timer->isActive());
        slide.setAutoAdvanceDuration(1);
        service.model->presentation()->updateSlide(1, slide);
        QTRY_COMPARE(service.live(), 2);
    }

    /// A countdown of the old presentation would change slides in the new one
    void newPresentationEndsTheCountdown()
    {
        Service service({60, 0});
        service.press("onNextSlide");
        QVERIFY(service.timer->isActive());
        QTimer discard;
        connect(&discard, &QTimer::timeout, this, [] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Discard)->click();
        });
        discard.start(50);
        service.press("newPresentation");
        QTest::qWait(100);
        QCOMPARE(service.live(), 0);
        QVERIFY(!service.timer->isActive());
    }

    // === Setting the time of a group ===

    void groupTimeIsSetFromTheMenu()
    {
        Service service({});
        auto* group = new SlideGroupItem("Notices", {Slide("one"), Slide("two")});
        service.model->insertItem(1, group);
        service.press("onNextSlide");
        QVERIFY(!service.timer->isActive());

        QString question;
        service.setGroupTime(20, &question);
        QVERIFY2(question.contains("Notices"), qPrintable(question));
        QCOMPARE(service.groupTime(1), 20);
        QTRY_COMPARE(service.timer->totalDuration(), 20);   // it is live
        QVERIFY(service.window.isWindowModified() || service.window.windowTitle().contains('*'));

        service.setGroupTime(0);
        QCOMPARE(service.groupTime(1), 0);
        QTRY_VERIFY(!service.timer->isActive());

        service.press("onUndo");
        QCOMPARE(service.groupTime(1), 20);
        service.press("onUndo");
        QCOMPARE(service.groupTime(1), 0);
    }

    void cancelledGroupTimeChangesNothing()
    {
        Service service({});
        auto* group = new SlideGroupItem("Group", {Slide("one")});
        group->setDefaultAutoAdvanceDuration(9);
        service.model->insertItem(1, group);
        service.view(1);
        service.inDialog("onSetGroupAutoAdvance", [](QDialog* dialog) {
            auto* input = qobject_cast<QInputDialog*>(dialog);
            QVERIFY(input);
            QCOMPARE(input->intValue(), 9);
            input->setIntValue(30);
            input->reject();
        });
        QCOMPARE(service.groupTime(1), 9);
    }

    void groupTimeIsInTheEditMenu()
    {
        Service service({});
        for (QMenu* menu : service.window.findChildren<QMenu*>())
            if (menu->title().remove('&') == "Auto-Advance")
                for (QAction* action : menu->actions())
                    if (action->text().remove('&') == "For Whole Item...")
                        return;
        QFAIL("not found");
    }

    /// "0 = disabled" would be wrong for a slide of a group with a time
    void slideSaysWhatZeroMeans()
    {
        Service service({});
        auto* group = new SlideGroupItem("Group", {Slide("one")});
        group->setDefaultAutoAdvanceDuration(12);
        service.model->insertItem(1, group);

        QStringList texts;
        for (int item : {0, 1}) {
            service.view(item);
            service.inDialog("onSetSlideAutoAdvance", [&texts](QDialog* dialog) {
                texts << qobject_cast<QInputDialog*>(dialog)->labelText();
                dialog->reject();
            });
            service.inDialog("onEditSlide", [&texts](QDialog* dialog) {
                for (QSpinBox* box : dialog->findChildren<QSpinBox*>())
                    if (box->toolTip().startsWith("Auto-advance"))
                        texts << box->text();
                dialog->reject();
            });
        }
        QCOMPARE(texts.size(), 4);
        QVERIFY(texts[0].contains("disabled"));
        QCOMPARE(texts[1], QString("Disabled"));
        QVERIFY2(texts[2].contains("12") && !texts[2].contains("disabled"), qPrintable(texts[2]));
        QVERIFY2(texts[3].contains("12"), qPrintable(texts[3]));
    }

    void groupTimeIsKeptInTheLibrary()
    {
        Service service({});
        auto* group = new SlideGroupItem("Notices", {Slide("one"), Slide("two")});
        group->setDefaultAutoAdvanceDuration(15);
        service.model->insertItem(1, group);
        service.view(1);
        service.inDialog("onSaveCurrentGroupToLibrary", [](QDialog* dialog) { dialog->accept(); });

        SlideGroupLibrary library;   // as after a restart
        QVERIFY(library.loadLibrary());
        QCOMPARE(library.groupCount(), 1);
        const int id = library.allGroups().first().id;
        QMetaObject::invokeMethod(&service.window, "onInsertSlideGroupFromLibrary",
                                  Qt::DirectConnection, Q_ARG(int, id));
        QCOMPARE(service.model->presentation()->itemCount(), 3);
        QCOMPARE(service.groupTime(2), 15);

        // "Update in Library"
        service.view(2);
        service.setGroupTime(25);
        service.press("onUpdateLibraryGroup");
        QVERIFY(library.loadLibrary());
        QCOMPARE(LibrarySlideGroup::fromJson(library.getGroup(id).toJson())
                     .defaultAutoAdvanceDuration, 25);
    }

    /// The passage becomes a slide group then
    void groupTimeSurvivesReorderingScripture()
    {
        Service service({});
        auto* passage = ScriptureItem::fromJson(
            {{"type", "scripture"}, {"reference", "John 3:16-17"}, {"translation", "KJV"},
             {"oneVersePerSlide", true}, {"defaultAutoAdvanceDuration", 8},
             {"verses", QJsonArray{
                 QJsonObject{{"book", "John"}, {"chapter", 3}, {"verse", 16}, {"text", "For God"}},
                 QJsonObject{{"book", "John"}, {"chapter", 3}, {"verse", 17}, {"text", "Sent not"}}}}},
            nullptr, nullptr);
        QVERIFY(passage);
        service.model->insertItem(1, passage);
        QVERIFY(passage->slideCount() >= 2);
        std::unique_ptr<QMimeData> dragged(service.model->mimeData({service.model->index(1)}));
        QVERIFY(service.model->dropMimeData(dragged.get(), Qt::MoveAction, 3, 0, {}));
        QVERIFY(qobject_cast<SlideGroupItem*>(service.model->presentation()->itemAt(1)));
        QCOMPARE(service.groupTime(1), 8);
    }

    // === Who sees the countdown ===

    void confidenceMonitorConnectingLaterKnowsAboutThePause()
    {
        Service service({60, 0});
        service.press("onNextSlide");
        service.press("toggleAutoAdvancePause");
        Display confidence("confidence");
        QTRY_VERIFY(!confidence.countdown().isEmpty());
        QCOMPARE(confidence.countdown()["active"].toBool(), true);
        QCOMPARE(confidence.countdown()["paused"].toBool(), true);
        QCOMPARE(confidence.countdown()["totalDuration"].toInt(), 60);
    }

    /// It still shows the countdown of the control app that crashed
    void confidenceMonitorOfACrashedControlAppForgetsTheCountdown()
    {
        ControlWindow window;
        window.show();
        Display confidence("confidence");
        QTRY_VERIFY(!confidence.countdown().isEmpty());
        QCOMPARE(confidence.countdown()["active"].toBool(), false);
    }

    void operatorSeesThePause()
    {
        Service service({60, 0});
        const auto label = [&service] {
            for (QLabel* label : service.window.findChildren<QLabel*>())
                if (label->isVisible() && label->text().startsWith("Auto-advance"))
                    return label->text();
            return QString();
        };
        QCOMPARE(label(), QString());
        service.press("onNextSlide");
        QCOMPARE(label(), QString("Auto-advance: 60s"));
        service.press("toggleAutoAdvancePause");
        QVERIFY(label().contains("(paused)"));
        service.press("toggleAutoAdvancePause");
        QVERIFY(!label().contains("(paused)"));
    }
};

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    isolateStorage();
    SettingsManager().setRemoteControlEnabled(false);
    AutoAdvanceTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "AutoAdvanceTest.moc"
