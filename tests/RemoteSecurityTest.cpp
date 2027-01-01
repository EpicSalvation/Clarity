// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The phone remote must not let just anyone on the church Wi-Fi change slides.
 *
 * The tests talk to the real server over a real WebSocket, the way a phone (or
 * someone poking at the port with a script) does.
 */

#include "TestSupport.h"

#include "Control/ControlWindow.h"
#include "Control/SettingsDialog.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/RemoteServer.h"
#include "Core/SettingsManager.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWebSocket>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// Not the default 8080, which a real Clarity on this machine may be using.
constexpr quint16 PORT = 18080;

/// A phone, without the web page.
class Phone {
public:
    Phone()
    {
        QObject::connect(&socket, &QWebSocket::textMessageReceived, [this](const QString& text) {
            messages << QJsonDocument::fromJson(text.toUtf8()).object();
        });
        socket.open(QUrl(QString("ws://127.0.0.1:%1").arg(PORT + 1)));
    }

    bool connected() { return QTest::qWaitFor([this] { return socket.state() == QAbstractSocket::ConnectedState; }); }

    void send(const QJsonObject& message)
    {
        socket.sendTextMessage(QJsonDocument(message).toJson(QJsonDocument::Compact));
    }

    /// Waits for a message of this type; empty if none arrives.
    QJsonObject receive(const QString& type)
    {
        QJsonObject found;
        (void)QTest::qWaitFor([&] {
            while (!messages.isEmpty() && found.isEmpty()) {
                const QJsonObject message = messages.takeFirst();
                if (message["type"] == type)
                    found = message;
            }
            return !found.isEmpty();
        }, 3000);
        return found;
    }

    bool logIn(const QString& pin)
    {
        send({{"type", "auth"}, {"pin", pin}});
        return receive("authResponse")["success"].toBool();
    }

    QWebSocket socket;
    QList<QJsonObject> messages;
};

} // namespace

class RemoteSecurityTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        wipeStorage();
        // As on a fresh install, but without pop-ups and network access
        QSettings().clear();
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlPort(PORT);
    }

    // ---- Defaults ---------------------------------------------------------

    void pinIsRequiredByDefault()
    {
        SettingsManager settings;
        QVERIFY(settings.remoteControlPinEnabled());
        const QString pin = settings.remoteControlPin();
        QVERIFY2(QRegularExpression("^[0-9]{6}$").match(pin).hasMatch(), qPrintable(pin));

        // The same one next Sunday, but not the same one in every church
        QCOMPARE(SettingsManager().remoteControlPin(), pin);
        settings.resetToDefaults();
        QVERIFY(settings.remoteControlPin() != pin);
    }

    void turningThePinOffIsRemembered()
    {
        SettingsManager().setRemoteControlPinEnabled(false);
        QVERIFY(!SettingsManager().remoteControlPinEnabled());
    }

    // ---- The server -------------------------------------------------------

    void slidesCannotBeChangedWithoutThePin()
    {
        ControlWindow window;
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        auto* model = window.findChild<PresentationModel*>();
        model->addSlide(Slide("Second", Qt::blue, Qt::white));
        model->setCurrentSlideIndex(0);

        Phone phone;
        QVERIFY(phone.connected());
        phone.send({{"action", "next"}});
        QCOMPARE(phone.receive("error")["error"].toString(), QString("Authentication required"));
        QCOMPARE(model->currentSlideIndex(), 0);

        QVERIFY(phone.logIn(SettingsManager().remoteControlPin()));
        phone.send({{"action", "next"}});
        QTRY_COMPARE(model->currentSlideIndex(), 1);
    }

    // ---- What the phone shows and does ------------------------------------

    /// Scripture with its reference on the slide keeps the text in zones
    void textOfTemplateSlidesIsShown()
    {
        SettingsManager().setRemoteControlPinEnabled(false);
        ControlWindow window;
        QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        auto* model = window.findChild<PresentationModel*>();
        for (const char* verse : {"Jesus wept.", "See how he loved him!"}) {
            // Like the displays, the phone must not show the unused plain text
            Slide slide("unused", Qt::blue, Qt::white);
            slide.setSlideTemplate(SlideTemplate::Scripture);
            auto zones = Slide::createTemplateZones(SlideTemplate::Scripture);
            for (TextZone& zone : zones)
                zone.text = zone.id == "body" ? verse : "John 11";
            slide.setTextZones(zones);
            model->addSlide(slide);
        }
        Phone phone;
        QVERIFY(phone.connected());
        phone.receive("init");
        phone.send({{"action", "goto:1"}});
        QJsonObject update;
        do {
            update = phone.receive("slideUpdate");
        } while (!update.isEmpty() && update["currentIndex"] != 1);
        QCOMPARE(update["currentText"].toString(), "John 11\nJesus wept.");
        QCOMPARE(update["nextText"].toString(), "John 11\nSee how he loved him!");
    }

    void commandsThatMakeNoSense()
    {
        SettingsManager().setRemoteControlPinEnabled(false);
        ControlWindow window;
        Phone phone;
        QVERIFY(phone.connected());
        // Also before a presentation is open
        for (int round = 0; round < 2; ++round) {
            for (const char* action : {"goto:5", "goto:-1", "goto:99999999999", "goto:", "dance", "prev", "first", "last"})
                phone.send({{"action", action}});
            QTest::qWait(100);
            QMetaObject::invokeMethod(&window, "newPresentation", Qt::DirectConnection);
        }
        auto* model = window.findChild<PresentationModel*>();
        QCOMPARE(model->currentSlideIndex(), 0);
        phone.send({{"type", "checkAuth"}});
        QVERIFY(!phone.receive("authStatus").isEmpty());
    }

    /// Otherwise the remote is missing without any explanation
    void unusablePortIsPointedOut()
    {
        QTcpServer other;
        QVERIFY(other.listen(QHostAddress::Any, PORT));
        ControlWindow window;
        const auto status = [&] {
            QStringList texts;
            for (QLabel* label : window.findChildren<QLabel*>()) {
                if (label->text().startsWith("Remote"))
                    texts << label->text();
            }
            return texts.join('|');
        };
        QVERIFY2(status().contains(QString::number(PORT)), qPrintable(status()));
        QVERIFY2(!status().contains("http"), qPrintable(status()));

        // Choosing another one helps
        window.findChild<SettingsManager*>()->setRemoteControlPort(PORT + 10);
        QVERIFY2(status().contains("http"), qPrintable(status()));
    }

    void lastPortIsRefused()
    {
        SettingsManager settings;
        settings.setRemoteControlPort(65535);   // the one after it is needed, too
        QCOMPARE(settings.remoteControlPort(), PORT);
        SettingsDialog dialog(&settings, nullptr);
        for (QSpinBox* box : dialog.findChildren<QSpinBox*>())
            QVERIFY(box->maximum() < 65535);
    }

    /// Settings files from older versions can say "PIN required" without a PIN.
    void emptyPinNeverWorks()
    {
        RemoteServer server(PORT);
        server.setPin(true, "");
        QVERIFY(server.start());
        Phone phone;
        QVERIFY(phone.connected());
        QVERIFY(!phone.logIn(""));

        QSettings().setValue("RemoteControl/PinEnabled", true);
        QSettings().setValue("RemoteControl/Pin", "");
        QCOMPARE(SettingsManager().remoteControlPin().length(), 6);
    }

    void connectedPhonesAreAskedForANewPin()
    {
        RemoteServer server(PORT);
        server.setPin(false, "");
        QVERIFY(server.start());
        Phone phone;
        QVERIFY(phone.connected());
        QVERIFY(!phone.receive("init").isEmpty());

        server.setPin(true, "123456");
        const QJsonObject status = phone.receive("authStatus");
        QVERIFY(!status.isEmpty());
        QVERIFY(status["pinRequired"].toBool());
        QVERIFY(!status["authenticated"].toBool());
    }

    void scannedCodeContainsThePin()
    {
        RemoteServer server(PORT);
        server.setPin(true, "123456");
        // After the '#', which browsers don't send over the network
        QCOMPARE(server.connectUrl(), server.serverUrl() + "/#pin=123456");
        server.setPin(false, "123456");
        QCOMPARE(server.connectUrl(), server.serverUrl());
    }

    // ---- Settings ---------------------------------------------------------

    /// This used to be discarded without a word, leaving no PIN at all.
    void tooShortPinIsRefused()
    {
        SettingsManager settings;
        const QString before = settings.remoteControlPin();
        SettingsDialog dialog(&settings, nullptr);
        auto* pinEdit = dialog.findChild<QLineEdit*>("remotePinEdit");
        QVERIFY(pinEdit);
        QCOMPARE(pinEdit->text(), before);
        QCOMPARE(pinEdit->echoMode(), QLineEdit::Normal);   // it has to be read out to others
        dialog.show();

        int warnings = 0;
        QTimer timer;
        connect(&timer, &QTimer::timeout, this, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                ++warnings;
                box->accept();
            }
        });
        timer.start(10);
        auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);

        pinEdit->setText("12");
        ok->click();
        QCOMPARE(warnings, 1);
        QVERIFY(dialog.isVisible());
        QCOMPARE(settings.remoteControlPin(), before);

        pinEdit->setText("4321");
        ok->click();
        QVERIFY(!dialog.isVisible());
        QCOMPARE(settings.remoteControlPin(), QString("4321"));
    }
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    // ControlWindow claims the "clarity-ipc" socket in the temp folder on Unix;
    // it must not take it from a real, running Clarity
    QTemporaryDir temp;
    qputenv("TMPDIR", temp.path().toLocal8Bit());

    QApplication app(argc, argv);
    isolateStorage();
    RemoteSecurityTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "RemoteSecurityTest.moc"
