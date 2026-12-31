// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Messages between the control app and the displays.
 *
 * A socket delivers bytes, not messages: several can arrive at once, or one in
 * many pieces. To decide what arrives when, one side of the connection is a
 * plain socket here and only the other is Clarity's.
 */

#include "TestSupport.h"

#include "Confidence/ConfidenceDisplay.h"
#include "Core/IpcClient.h"
#include "Core/IpcServer.h"
#include "Core/Slide.h"
#include "Output/OutputDisplay.h"

#include <QGuiApplication>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTest>

#include <memory>

using namespace Clarity;
using namespace TestSupport;

namespace {

/// Longer than the pause between two attempts to reconnect
constexpr int RECONNECT_TIMEOUT = 10000;

QByteArray line(const QJsonObject& message)
{
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

/// The nth message a spy on messageReceived() has seen
QJsonObject message(const QSignalSpy& spy, int index)
{
    return spy.at(index).last().toJsonObject();
}

/// Writes everything, even though nobody runs the receiver's event loop
void writeAll(QLocalSocket* socket, const QByteArray& data)
{
    socket->write(data);
    while (socket->bytesToWrite() > 0)
        QVERIFY(socket->waitForBytesWritten(10000));
}

/// A control app that sends exactly the bytes it is told to
class RawServer
{
public:
    RawServer()
    {
        QLocalServer::removeServer(IpcServer::SERVER_NAME);
        if (!server.listen(IpcServer::SERVER_NAME))
            qFatal("Can't listen. Is Clarity running?");
    }
    void waitForClient()
    {
        if (!QTest::qWaitFor([this] { return server.hasPendingConnections(); }, RECONNECT_TIMEOUT))
            qFatal("The display didn't connect");
        client = server.nextPendingConnection();
    }
    void send(const QByteArray& data)
    {
        client->write(data);
        client->flush();
    }

    QLocalServer server;
    QLocalSocket* client = nullptr;
};

QJsonObject slideMessage(const QString& text)
{
    return {{"type", "slideData"}, {"index", 0}, {"slide", Slide(text).toJson()}};
}

} // namespace

class IpcTest : public QObject {
    Q_OBJECT

private:
    /// Rows for both directions: bytes in pieces, and the messages in them
    static void streams()
    {
        QTest::addColumn<QList<QByteArray>>("pieces");
        QTest::addColumn<QStringList>("texts");

        const QString umlaut = QString::fromUtf8("Größe 🎵");
        const QByteArray one = line({{"type", "a"}, {"text", umlaut}});
        const QByteArray two = line({{"type", "b"}, {"text", "line\nbreak"}});

        QTest::newRow("one") << QList<QByteArray>{one} << QStringList{umlaut};
        QTest::newRow("two at once")
            << QList<QByteArray>{one + two} << QStringList{umlaut, "line\nbreak"};
        QTest::newRow("one and a half, then the rest")
            << QList<QByteArray>{one + two.left(9), two.mid(9)}
            << QStringList{umlaut, "line\nbreak"};
        QTest::newRow("end of line arrives alone")
            << QList<QByteArray>{one.chopped(1), "\n"} << QStringList{umlaut};

        QList<QByteArray> bytes;   // also cuts characters in half
        for (char c : one)
            bytes << QByteArray(1, c);
        QTest::newRow("byte by byte") << bytes << QStringList{umlaut};

        // Whatever can't be understood must not take the next message with it
        for (const char* bad : {"", "nonsense", "{\"type\":\"a\"", "[1,2]", "42", "\xff\xfe"})
            QTest::addRow("after \"%s\"", QByteArray(bad).toPercentEncoding().constData())
                << QList<QByteArray>{QByteArray(bad) + '\n' + one} << QStringList{umlaut};
    }

    static void compareTexts(const QSignalSpy& received)
    {
        QFETCH(QStringList, texts);
        QTRY_COMPARE_GE(received.count(), texts.size());
        QTest::qWait(30);   // one too many would arrive now
        QStringList actual;
        for (int i = 0; i < received.count(); ++i)
            actual << message(received, i)["text"].toString();
        QCOMPARE(actual, texts);
    }

private slots:
    void init() { wipeStorage(); }

    // === Arriving at a display ===

    void displayReceives_data() { streams(); }
    void displayReceives()
    {
        QFETCH(QList<QByteArray>, pieces);
        RawServer server;
        IpcClient client("output");
        QSignalSpy received(&client, &IpcClient::messageReceived);
        client.connectToServer();
        server.waitForClient();
        for (const QByteArray& piece : pieces) {
            server.send(piece);
            QTest::qWait(1);
        }
        compareTexts(received);
        QVERIFY(client.isConnected());
    }

    /// Pictures are sent at full size, two at a time to the confidence monitor
    void displayReceivesBigPictures()
    {
        RawServer server;
        IpcClient client("confidence");
        QSignalSpy received(&client, &IpcClient::messageReceived);
        QSignalSpy disconnected(&client, &IpcClient::disconnected);
        client.connectToServer();
        server.waitForClient();
        const QString pictures(80 * 1024 * 1024, 'A');
        server.send(line({{"type", "confidenceData"}, {"pictures", pictures}}));
        QTRY_VERIFY_WITH_TIMEOUT(received.count() + disconnected.count() > 0, 30000);
        QCOMPARE(disconnected.count(), 0);
        QVERIFY(message(received, 0)["pictures"].toString() == pictures);
    }

    /// A display that was busy for a moment finds several slides waiting
    void displayCatchesUp()
    {
        RawServer server;
        IpcClient client("output");
        QSignalSpy received(&client, &IpcClient::messageReceived);
        QSignalSpy disconnected(&client, &IpcClient::disconnected);
        client.connectToServer();
        server.waitForClient();
        QTRY_VERIFY(client.isConnected());
        const QString picture(20 * 1024 * 1024, 'A');
        for (int i = 0; i < 4; ++i)
            writeAll(server.client, line({{"index", i}, {"picture", picture}}));
        QTRY_VERIFY_WITH_TIMEOUT(received.count() == 4 || disconnected.count() > 0, 30000);
        QCOMPARE(disconnected.count(), 0);
        for (int i = 0; i < 4; ++i)
            QCOMPARE(message(received, i)["index"].toInt(), i);
    }

    // === Arriving at the control app ===

    void controlReceives_data() { streams(); }
    void controlReceives()
    {
        QFETCH(QList<QByteArray>, pieces);
        IpcServer server;
        QVERIFY(server.start());
        QSignalSpy received(&server, &IpcServer::messageReceived);
        QLocalSocket client;
        client.connectToServer(IpcServer::SERVER_NAME);
        QVERIFY(client.waitForConnected());
        for (const QByteArray& piece : pieces) {
            client.write(piece);
            client.flush();
            QTest::qWait(1);
        }
        compareTexts(received);
        QCOMPARE(client.state(), QLocalSocket::ConnectedState);
    }

    /// Any program of this user can connect
    void endlessMessageIsCutOff()
    {
        IpcServer server;
        QVERIFY(server.start());
        IpcClient display("output");
        display.connectToServer();
        QTRY_VERIFY(server.hasClientType("output"));

        QLocalSocket runaway;
        QSignalSpy disconnected(&runaway, &QLocalSocket::disconnected);
        runaway.connectToServer(IpcServer::SERVER_NAME);
        QVERIFY(runaway.waitForConnected());
        runaway.write(QByteArray(65 * 1024 * 1024, 'A'));
        QTRY_COMPARE_WITH_TIMEOUT(disconnected.count(), 1, 30000);

        QSignalSpy received(&display, &IpcClient::messageReceived);
        server.sendToClientType("output", {{"type", "clearOutput"}});
        QTRY_COMPARE(received.count(), 1);
    }

    void messagesReachTheRightDisplays()
    {
        IpcServer server;
        QVERIFY(server.start());
        IpcClient output("output"), second("output"), confidence("confidence");
        QSignalSpy toOutput(&output, &IpcClient::messageReceived);
        QSignalSpy toSecond(&second, &IpcClient::messageReceived);
        QSignalSpy toConfidence(&confidence, &IpcClient::messageReceived);
        QSignalSpy identified(&server, &IpcServer::messageReceived);
        for (IpcClient* client : {&output, &second, &confidence})
            client->connectToServer();
        QTRY_COMPARE(identified.count(), 3);

        QVERIFY(server.sendToClientType("output", {{"text", "output"}}));
        QVERIFY(!server.sendToClientType("ndi", {{"text", "ndi"}}));
        server.sendToAll({{"text", "all"}});
        QTRY_COMPARE(toConfidence.count(), 1);
        QTRY_COMPARE(toOutput.count(), 2);
        QTRY_COMPARE(toSecond.count(), 2);
        QCOMPARE(message(toConfidence, 0)["text"].toString(), QString("all"));
        QCOMPARE(message(toOutput, 0)["text"].toString(), QString("output"));
    }

    /// The control app restarts a crashed display, but not a closed one
    void goodbyeInTheLastMomentCounts_data()
    {
        QTest::addColumn<QByteArray>("goodbye");
        QTest::addColumn<int>("lost");
        QTest::newRow("closed") << line({{"type", "closing"}}) << 0;
        QTest::newRow("crashed") << QByteArray() << 1;
        QTest::newRow("crashed while writing") << QByteArray("{\"type\":\"clos") << 1;
    }
    void goodbyeInTheLastMomentCounts()
    {
        QFETCH(QByteArray, goodbye);
        IpcServer server;
        QVERIFY(server.start());
        QSignalSpy lost(&server, &IpcServer::clientLost);
        QSignalSpy disconnected(&server, &IpcServer::clientDisconnected);
        QLocalSocket client;
        client.connectToServer(IpcServer::SERVER_NAME);
        QVERIFY(client.waitForConnected());
        client.write(line({{"type", "connect"}, {"clientType", "output"}}) + goodbye);
        client.disconnectFromServer();
        QTRY_COMPARE(disconnected.count(), 1);
        QTEST(int(lost.count()), "lost");
    }

    // === Connecting ===

    void displayStartedFirstWaitsForTheControlApp()
    {
        IpcClient client("output");
        client.connectToServer();
        QTest::qWait(100);
        QVERIFY(!client.isConnected());
        IpcServer server;
        QVERIFY(server.start());
        QTRY_VERIFY_WITH_TIMEOUT(server.hasClientType("output"), RECONNECT_TIMEOUT);
    }

    void displayReconnectsEveryTime()
    {
        IpcClient client("output");
        for (int i = 0; i < 3; ++i) {
            IpcServer server;
            QVERIFY(server.start());
            if (i == 0)
                client.connectToServer();
            QTRY_VERIFY_WITH_TIMEOUT(server.hasClientType("output"), RECONNECT_TIMEOUT);
            server.stop();
            QTRY_VERIFY(!client.isConnected());
        }
    }

    /// What the crashed control app didn't finish must not garble the next one
    void unfinishedMessageIsForgotten()
    {
        IpcClient client("output");
        QSignalSpy received(&client, &IpcClient::messageReceived);
        {
            RawServer crashing;
            client.connectToServer();
            crashing.waitForClient();
            crashing.send("{\"type\":\"slideDa");
            QTest::qWait(50);
        }
        QTRY_VERIFY(!client.isConnected());
        RawServer server;
        server.waitForClient();
        server.send(line({{"text", "complete"}}));
        QTRY_COMPARE(received.count(), 1);
        QCOMPARE(message(received, 0)["text"].toString(), QString("complete"));
    }

    void disconnectingOnPurposeIsFinal()
    {
        IpcServer server;
        QVERIFY(server.start());
        IpcClient client("output");
        client.connectToServer();
        QTRY_VERIFY(server.hasClientType("output"));
        client.disconnectFromServer();
        QTRY_VERIFY(!server.hasClientType("output"));
        QTest::qWait(2500);   // it would be back by now
        QVERIFY(!client.isConnected());
    }

    // === What stays on screen ===

    void screenSurvivesTheControlApp()
    {
        auto server = std::make_unique<IpcServer>();
        QVERIFY(server->start());
        OutputDisplay output;
        ConfidenceDisplay confidence;
        QTRY_VERIFY(server->hasClientType("output") && server->hasClientType("confidence"));
        server->sendToAll(slideMessage("Before"));
        QTRY_COMPARE(output.slideText(), QString("Before"));
        QTRY_COMPARE(confidence.currentSlideText(), QString("Before"));

        server.reset();
        QTRY_VERIFY(!output.ipcClient()->isConnected());
        QCOMPARE(output.slideText(), QString("Before"));
        QCOMPARE(confidence.currentSlideText(), QString("Before"));
        QVERIFY(!output.isCleared());

        server = std::make_unique<IpcServer>();
        QVERIFY(server->start());
        QTRY_VERIFY_WITH_TIMEOUT(server->hasClientType("output")
                                 && server->hasClientType("confidence"), RECONNECT_TIMEOUT);
        QCOMPARE(output.slideText(), QString("Before"));
        server->sendToAll(slideMessage("After"));
        QTRY_COMPARE(output.slideText(), QString("After"));
        QTRY_COMPARE(confidence.currentSlideText(), QString("After"));
    }

    /// An empty blue slide would replace the lyrics
    void messageWithoutASlideChangesNothing_data()
    {
        QTest::addColumn<QJsonObject>("broken");
        QTest::newRow("no slide") << QJsonObject{{"type", "slideData"}};
        QTest::newRow("not a slide") << QJsonObject{{"type", "slideData"}, {"slide", "text"}};
        QTest::newRow("confidence") << QJsonObject{{"type", "confidenceData"}};
        QTest::newRow("unknown type") << QJsonObject{{"type", "fromTheFuture"}};
        QTest::newRow("no type") << QJsonObject{{"slide", Slide("Wrong").toJson()}};
    }
    void messageWithoutASlideChangesNothing()
    {
        QFETCH(QJsonObject, broken);
        IpcServer server;
        QVERIFY(server.start());
        OutputDisplay output;
        ConfidenceDisplay confidence;
        QTRY_VERIFY(server.hasClientType("output") && server.hasClientType("confidence"));
        QSignalSpy toOutput(output.ipcClient(), &IpcClient::messageReceived);
        QSignalSpy toConfidence(confidence.ipcClient(), &IpcClient::messageReceived);
        server.sendToAll(slideMessage("Lyrics"));
        server.sendToAll(broken);
        QTRY_COMPARE(toOutput.count(), 2);
        QTRY_COMPARE(toConfidence.count(), 2);
        QCOMPARE(output.slideText(), QString("Lyrics"));
        QCOMPARE(confidence.currentSlideText(), QString("Lyrics"));
    }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    isolateStorage();
    IpcTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "IpcTest.moc"
