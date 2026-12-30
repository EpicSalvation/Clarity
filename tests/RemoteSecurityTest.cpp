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
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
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
