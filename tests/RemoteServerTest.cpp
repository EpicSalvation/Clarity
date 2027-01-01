// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * The server of the phone remote, its web page and the QR code.
 *
 * The server is the real one, reached over the network like a phone does. The
 * page's script runs in Qt's JavaScript engine, in a browser made of stubs. The
 * QR code is read by a small decoder written from the specification, which
 * shares no code with the generator.
 *
 * What the control window does with the commands is in RemoteSecurityTest.
 */

#include "Core/QrCode.h"
#include "Core/RemoteServer.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QTest>
#include <QTranslator>
#include <QWebSocket>

#include <memory>
#include <vector>

using namespace Clarity;

namespace {

/// RemoteSecurityTest uses 18080, and a real Clarity 8080
constexpr quint16 PORT = 18180;
const QString PIN = "123456";

/// A phone, without the web page
class Phone {
public:
    explicit Phone(const QString& origin = QString()) : socket(origin)
    {
        QObject::connect(&socket, &QWebSocket::textMessageReceived, &socket, [this](const QString& text) {
            messages << QJsonDocument::fromJson(text.toUtf8()).object();
        });
        QObject::connect(&socket, &QWebSocket::disconnected, &socket, [this] { ended = true; });
        socket.open(QUrl(QString("ws://127.0.0.1:%1").arg(PORT + 1)));
    }
    bool isOpen() const { return socket.state() == QAbstractSocket::ConnectedState; }

    /// Whether the server lets it stay
    bool accepted()
    {
        if (!QTest::qWaitFor([this] { return isOpen() || ended; }, 3000) || ended)
            return false;
        send({{"type", "checkAuth"}});
        return !receive("authStatus", 1000).isEmpty();
    }
    void send(const QJsonObject& message)
    {
        socket.sendTextMessage(QJsonDocument(message).toJson(QJsonDocument::Compact));
    }
    QJsonObject receive(const QString& type, int timeout = 3000)
    {
        QJsonObject found;
        (void)QTest::qWaitFor([&] {
            while (!messages.isEmpty() && found.isEmpty()) {
                const QJsonObject message = messages.takeFirst();
                if (message["type"] == type)
                    found = message;
            }
            return !found.isEmpty() || ended;
        }, timeout);
        return found;
    }
    QJsonObject logIn(const QString& pin)
    {
        send({{"type", "auth"}, {"pin", pin}});
        return receive("authResponse");
    }
    QWebSocket socket;
    QList<QJsonObject> messages;
    bool ended = false;
};

/// What a browser sends first on a WebSocket connection
QByteArray handshake()
{
    return "GET / HTTP/1.1\r\nHost: 127.0.0.1:" + QByteArray::number(PORT + 1) +
           "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
           "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
}

/// Sends bytes to the web server and returns everything it answers
QByteArray http(const QList<QByteArray>& parts, int timeout = 3000)
{
    QTcpSocket socket;
    socket.connectToHost("127.0.0.1", PORT);
    if (!QTest::qWaitFor([&] { return socket.state() == QAbstractSocket::ConnectedState; }, 3000))
        return "not connected";
    for (const QByteArray& part : parts) {
        socket.write(part);
        QTest::qWait(20);
    }
    if (!QTest::qWaitFor([&] { return socket.state() == QAbstractSocket::UnconnectedState; }, timeout))
        return "still open";
    return socket.readAll();
}

QByteArray page(const QByteArray& path)
{
    const QByteArray answer = http({"GET " + path + " HTTP/1.1\r\nHost: clarity\r\n\r\n"});
    return answer.startsWith("HTTP/1.1 200") ? answer.mid(answer.indexOf("\r\n\r\n") + 4) : QByteArray();
}

/// The page's script, in a browser that consists of the few things it uses
class Browser {
public:
    explicit Browser(const QString& hash = QString(), const QString& storedPin = QString())
    {
        run(R"JS(
            var elements = {}, sockets = [], timers = [], listeners = {}, stored = {};
            function element() { return { style: {}, className: '', textContent: '', value: '', focus: function() {} }; }
            var document = {
                getElementById: function(id) { return elements[id] || (elements[id] = element()); },
                addEventListener: function(name, f) { listeners[name] = f; }
            };
            var window = { addEventListener: function(name, f) { listeners[name] = f; } };
            var localStorage = {
                getItem: function(k) { return k in stored ? stored[k] : null; },
                setItem: function(k, v) { stored[k] = v; },
                removeItem: function(k) { delete stored[k]; }
            };
            var location = { hash: '', hostname: '10.0.0.5', pathname: '/' };
            var history = { replaceState: function(a, b, url) { location.hash = ''; } };
            function setTimeout(f) { timers.push(f); return timers.length; }
            function clearTimeout(id) { if (id) timers[id - 1] = null; }
            function WebSocket(url) {
                this.url = url; this.readyState = 0; this.sent = []; sockets.push(this);
                this.send = function(text) { this.sent.push(text); };
                this.close = function() { if (this.readyState !== 3) { this.readyState = 3; this.onclose(); } };
            }
            WebSocket.OPEN = 1;
            function socket() { return sockets[sockets.length - 1]; }
            function open() { socket().readyState = 1; socket().onopen(); }
            function receive(data) { socket().onmessage({ data: JSON.stringify(data) }); }
            function runTimers() { var t = timers; timers = []; t.forEach(function(f) { if (f) f(); }); }
        )JS");
        run(QString("location.hash = '%1';").arg(hash));
        if (!storedPin.isEmpty())
            run(QString("stored.pin = '%1';").arg(storedPin));
        run(QString::fromUtf8(page("/app.js")));
    }
    QString run(const QString& script)
    {
        const QJSValue result = engine.evaluate(script);
        if (result.isError())
            errors << result.toString();
        return result.toString();
    }
    QString lastSent() { return run("socket().sent[socket().sent.length - 1]"); }
    bool asksForPin() { return run("elements.pinOverlay ? elements.pinOverlay.style.display : ''") == "flex"; }

    QJSEngine engine;
    QStringList errors;
};

/// Translates everything into a text with all characters that could do harm
class NastyTranslator : public QTranslator {
public:
    bool isEmpty() const override { return false; }
    QString translate(const char*, const char*, const char*, int) const override { return text(); }
    static QString text() { return "l'\"<b>&\\%1"; }
};

// === Reading a QR code ===

using Matrix = std::vector<std::vector<bool>>;

/// One bool per module, from the pixels at their centers. Checks the white
/// margin of four modules that scanners need.
Matrix modulesOf(const QImage& image, int moduleSize)
{
    const auto dark = [&](int x, int y) {
        return qGray(image.pixel(x * moduleSize + moduleSize / 2, y * moduleSize + moduleSize / 2)) < 128;
    };
    const int size = image.width() / moduleSize - 8;
    Matrix modules(size, std::vector<bool>(size));
    for (int y = -4; y < size + 4; ++y) {
        for (int x = -4; x < size + 4; ++x) {
            if (x >= 0 && y >= 0 && x < size && y < size)
                modules[y][x] = dark(x + 4, y + 4);
            else if (dark(x + 4, y + 4))
                return {};
        }
    }
    return modules;
}

/// The text of a QR code, or a message in brackets. For versions 1 to 6, which
/// hold up to 106 bytes at level M. Errors aren't corrected but reported.
QByteArray readQr(const Matrix& m)
{
    const int size = int(m.size());
    if (size < 21 || size > 41 || (size - 17) % 4)
        return "[size]";
    const int version = (size - 17) / 4;

    // The three corners, the timing patterns and the small square
    const auto ring = [&](int cx, int cy, int radius, bool value) {
        for (int d = -radius; d <= radius; ++d) {
            if (m[cy - radius][cx + d] != value || m[cy + radius][cx + d] != value
                || m[cy + d][cx - radius] != value || m[cy + d][cx + radius] != value)
                return false;
        }
        return true;
    };
    for (const auto& [x, y] : {std::pair{3, 3}, std::pair{size - 4, 3}, std::pair{3, size - 4}}) {
        if (!ring(x, y, 0, true) || !ring(x, y, 1, true) || !ring(x, y, 2, false) || !ring(x, y, 3, true))
            return "[corner]";
    }
    const int align = size - 7;
    if (version > 1 && (!ring(align, align, 0, true) || !ring(align, align, 1, false) || !ring(align, align, 2, true)))
        return "[alignment]";
    for (int i = 8; i < size - 8; ++i) {
        if (m[6][i] != (i % 2 == 0) || m[i][6] != (i % 2 == 0))
            return "[timing]";
    }

    // Format: error correction level and mask, stored twice
    int format = 0, second = 0;
    const int path[15][2] = {{8,0},{8,1},{8,2},{8,3},{8,4},{8,5},{8,7},{8,8},{7,8},{5,8},{4,8},{3,8},{2,8},{1,8},{0,8}};
    for (int i = 0; i < 15; ++i) {
        format |= int(m[path[i][1]][path[i][0]]) << i;
        second |= int(i < 8 ? m[8][size - 1 - i] : m[size - 15 + i][8]) << i;
    }
    if (format != second || !m[size - 8][8])
        return "[format]";
    format ^= 0x5412;
    int check = format;
    for (int i = 14; i >= 10; --i) {
        if (check >> i & 1)
            check ^= 0x537 << (i - 10);
    }
    if (check)
        return "[format check]";
    const int mask = format >> 10 & 7;
    const int level = format >> 13;   // 1 L, 0 M, 3 Q, 2 H

    // {error correction bytes per block, blocks} for levels M, L, H, Q
    static const int table[7][4][2] = {{},
        {{10,1},{7,1},{17,1},{13,1}}, {{16,1},{10,1},{28,1},{22,1}}, {{26,1},{15,1},{22,2},{18,2}},
        {{18,2},{20,1},{16,4},{26,2}}, {{24,2},{26,1},{22,4},{18,4}}, {{16,4},{18,2},{28,4},{24,4}}};
    const int eccSize = table[version][level][0];
    const int blockCount = table[version][level][1];

    const auto reserved = [&](int x, int y) {
        return (x < 9 && y < 9) || (x >= size - 8 && y < 9) || (x < 9 && y >= size - 8) || x == 6 || y == 6
            || (version > 1 && qAbs(x - align) <= 2 && qAbs(y - align) <= 2);
    };
    const auto flipped = [&](int x, int y) {
        switch (mask) {
        case 0: return (y + x) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (y + x) % 3 == 0;
        case 4: return (y / 2 + x / 3) % 2 == 0;
        case 5: return (y * x) % 2 + (y * x) % 3 == 0;
        case 6: return ((y * x) % 2 + (y * x) % 3) % 2 == 0;
        default: return ((y + x) % 2 + (y * x) % 3) % 2 == 0;
        }
    };
    // Bytes run in columns of two, up and down in turn, from the right
    std::vector<int> raw;
    int bits = 0, value = 0;
    bool up = true;
    for (int column = size - 1; column > 0; column -= 2, up = !up) {
        if (column == 6)
            --column;
        for (int i = 0; i < size; ++i) {
            const int y = up ? size - 1 - i : i;
            for (int x : {column, column - 1}) {
                if (reserved(x, y))
                    continue;
                value = value << 1 | int(m[y][x] != flipped(x, y));
                if (++bits == 8) {
                    raw.push_back(value);
                    bits = value = 0;
                }
            }
        }
    }

    // The blocks are interleaved. Later ones can have one more data byte.
    const int total = int(raw.size());
    const int shortData = total / blockCount - eccSize;
    const int longBlocks = total % blockCount;
    std::vector<std::vector<int>> blocks(blockCount);
    int next = 0;
    for (int i = 0; i <= shortData; ++i) {
        for (int b = i < shortData ? 0 : blockCount - longBlocks; b < blockCount; ++b)
            blocks[b].push_back(raw[next++]);
    }
    for (int i = 0; i < eccSize; ++i) {
        for (auto& block : blocks)
            block.push_back(raw[next++]);
    }

    // Each block, as a polynomial over GF(256), is zero at the powers of 2
    const auto times = [](int a, int b) {
        int product = 0;
        for (; b; b >>= 1) {
            if (b & 1)
                product ^= a;
            a = a << 1 ^ (a & 0x80 ? 0x11D : 0);
        }
        return product;
    };
    std::vector<int> data;
    for (const auto& block : blocks) {
        int root = 1;
        for (int i = 0; i < eccSize; ++i, root = times(root, 2)) {
            int sum = 0;
            for (int byte : block)
                sum = times(sum, root) ^ byte;
            if (sum)
                return "[error correction]";
        }
        data.insert(data.end(), block.begin(), block.end() - eccSize);
    }

    // 4 bits "bytes", 8 bits length, text
    if (data[0] >> 4 != 4)
        return "[mode]";
    const int length = (data[0] & 15) << 4 | data[1] >> 4;
    if (length + 2 > int(data.size()))
        return "[length]";
    QByteArray text;
    for (int i = 0; i < length; ++i)
        text += char((data[i + 1] & 15) << 4 | data[i + 2] >> 4);
    return text;
}

} // namespace

class RemoteServerTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        server = std::make_unique<RemoteServer>(PORT);
        server->setPin(true, PIN);
        QVERIFY(server->start());
    }
    void cleanup() { server.reset(); }

    // === PIN ===

    void lockedOutAfterFiveWrongPins()
    {
        server->setPinLockout(800);
        Phone phone;
        for (int i = 0; i < 5; ++i) {
            const QJsonObject answer = phone.accepted() ? phone.logIn("000000") : QJsonObject();
            QCOMPARE(answer["success"], QJsonValue(false));
            QVERIFY(!answer["lockedOut"].toBool());
        }
        // Now not even the right one works, and the answer doesn't give it away
        const QJsonObject right = phone.logIn(PIN);
        QCOMPARE(right["success"], QJsonValue(false));
        QVERIFY(right["lockedOut"].toBool());
        QCOMPARE(phone.logIn("000000"), right);

        // Connecting again doesn't help
        Phone again;
        QVERIFY(again.accepted());
        QVERIFY(again.logIn(PIN)["lockedOut"].toBool());
        again.send({{"action", "next"}});
        QVERIFY(!again.receive("error").isEmpty());

        QTest::qWait(900);
        QVERIFY(phone.logIn(PIN)["success"].toBool());
    }

    void rightPinForgivesTyposBefore()
    {
        Phone phone;
        QVERIFY(phone.accepted());
        for (int round = 0; round < 3; ++round) {
            for (int i = 0; i < 4; ++i)
                QVERIFY(!phone.logIn("999999")["success"].toBool());
            QVERIFY(phone.logIn(PIN)["success"].toBool());
        }
    }

    void lockoutDoesNotStopThoseLoggedIn()
    {
        Phone operatorPhone;
        QVERIFY(operatorPhone.accepted());
        QVERIFY(operatorPhone.logIn(PIN)["success"].toBool());
        Phone guesser;
        QVERIFY(guesser.accepted());
        for (int i = 0; i < 6; ++i)
            guesser.logIn("000000");
        QSignalSpy actions(server.get(), &RemoteServer::navigationRequested);
        operatorPhone.send({{"action", "next"}});
        QTRY_COMPARE(actions.count(), 1);
    }

    void slidesAreWithheldWithoutPin()
    {
        server->broadcastSlideUpdate(0, 2, "Confidential", "Next");
        Phone phone;
        QVERIFY(phone.accepted());
        server->broadcastSlideUpdate(1, 2, "Confidential", "");
        server->broadcastStatus(true, true);
        phone.logIn("000000");
        QTest::qWait(50);
        for (const QJsonObject& message : phone.messages)
            QVERIFY(!message.contains("currentText") && !message.contains("outputConnected"));
        QVERIFY(phone.logIn(PIN)["success"].toBool());
        QCOMPARE(phone.receive("init")["currentText"], "Confidential");
    }

    void restartLogsEveryoneOut()
    {
        // Several, because a new connection may get the memory of an old one
        for (int round = 0; round < 5; ++round) {
            std::vector<std::unique_ptr<Phone>> phones;
            for (int i = 0; i < 5; ++i) {
                phones.push_back(std::make_unique<Phone>());
                QVERIFY(phones.back()->accepted());
                QVERIFY(phones.back()->logIn(PIN)["success"].toBool());
            }
            server->stop();
            QCOMPARE(server->connectedClientCount(), 0);
            for (auto& phone : phones)
                QTRY_VERIFY(!phone->isOpen());
            QVERIFY(server->start());
            for (int i = 0; i < 5; ++i) {
                Phone stranger;
                QTRY_VERIFY(stranger.isOpen());
                stranger.send({{"type", "checkAuth"}});
                QCOMPARE(stranger.receive("authStatus")["authenticated"], QJsonValue(false));
            }
        }
    }

    // === Requests that are too big, damaged or never end ===

    void oversizedMessageEndsTheConnection()
    {
        Phone phone;
        QVERIFY(phone.accepted());
        phone.socket.sendTextMessage(QString(1024 * 1024, 'x'));
        QTRY_COMPARE_WITH_TIMEOUT(server->connectedClientCount(), 0, 2000);
        QVERIFY(Phone().accepted());
    }

    /// Qt took each bit of the rest for another error, which froze the program
    void garbageDoesNotFreezeTheProgram()
    {
        QTcpSocket vandal;
        vandal.connectToHost("127.0.0.1", PORT + 1);
        vandal.write(handshake());
        QTRY_COMPARE(server->connectedClientCount(), 1);
        QElapsedTimer timer;
        timer.start();
        vandal.write(QByteArray(200 * 1024, 'x'));
        QTRY_COMPARE_WITH_TIMEOUT(server->connectedClientCount(), 0, 2000);
        QTest::qWait(100);
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString("%1 ms").arg(timer.elapsed())));
        QVERIFY(Phone().accepted());
    }

    void damagedMessagesAreIgnored()
    {
        Phone phone;
        QVERIFY(phone.accepted());
        QSignalSpy actions(server.get(), &RemoteServer::navigationRequested);
        for (const char* text : {"", "{", "[]", "null", "{\"type\":5}", "{\"action\":{}}", "{\"type\":\"auth\"}",
                                 "{\"type\":\"auth\",\"pin\":123456}"})
            phone.socket.sendTextMessage(text);
        phone.socket.sendBinaryMessage(QByteArray(10, '\0'));
        QVERIFY(phone.accepted());
        QCOMPARE(actions.count(), 0);
        QVERIFY(phone.logIn(PIN)["success"].toBool());
    }

    void pagesAreServed()
    {
        QVERIFY(page("/").trimmed().endsWith("</html>"));
        QCOMPARE(page("/index.html"), page("/"));
        QVERIFY(page("/style.css").contains(".pin-overlay"));
        QVERIFY(page("/app.js").contains(QByteArray::number(PORT + 1)));
        // In pieces, as it can arrive over Wi-Fi
        QVERIFY(http({"GET / HT", "TP/1.1\r\nHost: x\r", "\n\r\n"}).startsWith("HTTP/1.1 200"));
        // None of them gives the PIN away
        QVERIFY(!(page("/") + page("/app.js")).contains(PIN.toUtf8()));
    }

    void otherPathsAreNotFound()
    {
        for (const char* request : {"GET /../CLAUDE.md", "GET /C:/Windows/win.ini", "GET //etc/passwd", "POST /", "GET /favicon.ico"})
            QVERIFY(http({QByteArray(request) + " HTTP/1.1\r\n\r\n"}).startsWith("HTTP/1.1 404"));
        QCOMPARE(http({"nonsense\r\n\r\n"}), QByteArray());
    }

    void oversizedRequestIsRefused()
    {
        QCOMPARE(http({"GET / HTTP/1.1\r\nX: " + QByteArray(20000, 'x')}), QByteArray());
        QCOMPARE(http({"GET / HTTP/1.1\r\nX: " + QByteArray(20000, 'x') + "\r\n\r\n"}), QByteArray());
        QVERIFY(!page("/").isEmpty());
    }

    /// Browsers open spare connections, and there is room for 32
    void idleConnectionsDoNotBlockThePage()
    {
        server->setHttpTimeout(300);
        std::vector<std::unique_ptr<QTcpSocket>> idle;
        for (int i = 0; i < 40; ++i) {
            idle.push_back(std::make_unique<QTcpSocket>());
            idle.back()->connectToHost("127.0.0.1", PORT);
        }
        QTest::qWait(600);
        QVERIFY(!page("/").isEmpty());
    }

    // === Connections ===

    void onlyOurOwnPageMayConnect_data()
    {
        QTest::addColumn<QString>("origin");
        QTest::addColumn<bool>("allowed");
        QTest::newRow("our page") << QString("http://127.0.0.1:%1").arg(PORT) << true;
        QTest::newRow("no browser") << "" << true;
        QTest::newRow("other site") << "https://example.com" << false;
        QTest::newRow("other site, same port") << QString("http://example.com:%1").arg(PORT) << false;
        QTest::newRow("other port") << "http://127.0.0.1:3000" << false;
        QTest::newRow("file") << "null" << false;
    }
    void onlyOurOwnPageMayConnect()
    {
        QFETCH(QString, origin);
        QFETCH(bool, allowed);
        QCOMPARE(Phone(origin).accepted(), allowed);
    }

    void placesAreFreedAgain()
    {
        std::vector<std::unique_ptr<Phone>> phones;
        for (int i = 0; i < 16; ++i) {
            phones.push_back(std::make_unique<Phone>());
            QVERIFY(phones.back()->accepted());
        }
        QVERIFY(!Phone().accepted());
        phones.pop_back();
        QTRY_COMPARE(server->connectedClientCount(), 15);
        QVERIFY(Phone().accepted());
    }

    /// A phone that left the Wi-Fi says nothing. Its place must not stay taken.
    void vanishedPhonesAreDropped()
    {
        server->setPingInterval(200);
        server->stop();
        QVERIFY(server->start());
        Phone present;
        QVERIFY(present.accepted());
        QTcpSocket vanished;   // doesn't answer anything after the handshake
        vanished.connectToHost("127.0.0.1", PORT + 1);
        vanished.write(handshake());
        QTRY_COMPARE(server->connectedClientCount(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(server->connectedClientCount(), 1, 2000);
        QTest::qWait(600);
        QVERIFY(present.isOpen());
    }

    void phonesLeavingDuringAnUpdate()
    {
        server->setPin(false, "");
        for (int round = 0; round < 5; ++round) {
            std::vector<std::unique_ptr<Phone>> phones;
            for (int i = 0; i < 8; ++i) {
                phones.push_back(std::make_unique<Phone>());
                QVERIFY(phones.back()->accepted());
            }
            for (int i = 0; i < 8; i += 2)
                phones[i]->socket.abort();
            for (int i = 0; i < 20; ++i)
                server->broadcastSlideUpdate(i, 20, QString(1000, 'x'), "");
            QCOMPARE(phones[1]->receive("slideUpdate")["currentIndex"], 0);
            QTRY_COMPARE(server->connectedClientCount(), 4);
        }
    }

    void portsThatCannotWork()
    {
        // The next port is needed, too
        RemoteServer last(65535);
        QVERIFY(!last.start());
        QVERIFY(!last.isRunning());
        // Another program uses it
        RemoteServer second(PORT);
        QVERIFY(!second.start());
        RemoteServer overlapping(PORT - 1);
        QVERIFY(!overlapping.start());
        QVERIFY(!overlapping.isRunning());
    }

    // === The web page ===

    void pageLogsIn()
    {
        Browser browser;
        QCOMPARE(browser.run("socket().url"), QString("ws://10.0.0.5:%1").arg(PORT + 1));
        browser.run("open()");
        QCOMPARE(browser.lastSent(), R"({"type":"checkAuth"})");
        browser.run("receive({type: 'authStatus', pinRequired: true, authenticated: false})");
        QVERIFY(browser.asksForPin());
        browser.run("elements.pinInput.value = '123456'; submitPin()");
        QCOMPARE(browser.lastSent(), R"({"type":"auth","pin":"123456"})");
        browser.run("receive({type: 'authResponse', success: true, pinRequired: true})");
        QVERIFY(!browser.asksForPin());
        QCOMPARE(browser.run("stored.pin"), "123456");
        browser.run("receive({type: 'init', currentIndex: 1, totalSlides: 3, currentText: 'A', nextText: ''})");
        QCOMPARE(browser.run("elements.currentNum.textContent + '/' + elements.totalNum.textContent"), "2/3");
        QCOMPARE(browser.run("elements.currentSlide.textContent"), "A");
        browser.run("send('next')");
        QCOMPARE(browser.lastSent(), R"({"action":"next"})");
        QCOMPARE(browser.errors, QStringList());
    }

    void scannedPinIsUsedAndHidden()
    {
        Browser browser("#pin=123456");
        QCOMPARE(browser.run("location.hash"), "");
        browser.run("open(); receive({type: 'authStatus', pinRequired: true, authenticated: false})");
        QCOMPARE(browser.lastSent(), R"({"type":"auth","pin":"123456"})");
        QVERIFY(!browser.asksForPin());
        QCOMPARE(browser.errors, QStringList());
    }

    void outdatedPinIsForgotten()
    {
        Browser browser("", "111111");
        browser.run("open(); receive({type: 'authStatus', pinRequired: true, authenticated: false})");
        browser.run("receive({type: 'authResponse', success: false, pinRequired: true})");
        QVERIFY(browser.asksForPin());
        QCOMPARE(browser.run("'pin' in stored"), "false");
        QCOMPARE(browser.run("elements.pinError.textContent"), "Incorrect PIN");
    }

    /// The remembered PIN may be right, so keep it
    void lockoutIsExplained()
    {
        Browser browser("", "123456");
        browser.run("open(); receive({type: 'authStatus', pinRequired: true, authenticated: false})");
        browser.run("receive({type: 'authResponse', success: false, pinRequired: true, lockedOut: true})");
        QVERIFY(browser.asksForPin());
        QCOMPARE(browser.run("stored.pin"), "123456");
        QVERIFY2(browser.run("elements.pinError.textContent").contains("Too many attempts"),
                 qPrintable(browser.run("elements.pinError.textContent")));
    }

    /// The Wi-Fi is often not back yet at the first try
    void pageKeepsTryingToConnect()
    {
        Browser browser;
        browser.run("open(); socket().close()");
        for (int tries = 2; tries <= 6; ++tries) {
            browser.run("runTimers()");
            QCOMPARE(browser.run("sockets.length"), QString::number(tries));
            browser.run("socket().onerror()");
        }
        // And again after it succeeded
        browser.run("runTimers(); open(); receive({type: 'authStatus', pinRequired: false, authenticated: true})");
        QCOMPARE(browser.run("elements.status.textContent"), "Connected");
        browser.run("socket().close(); runTimers()");
        QCOMPARE(browser.run("sockets.length"), "8");
        QCOMPARE(browser.errors, QStringList());
    }

    void translationsCannotBreakThePage()
    {
        NastyTranslator translator;
        QCoreApplication::installTranslator(&translator);
        Browser browser;
        browser.run("open(); receive({type: 'authStatus', pinRequired: false, authenticated: true})");
        const QString html = QString::fromUtf8(page("/"));
        QCoreApplication::removeTranslator(&translator);
        QCOMPARE(browser.errors, QStringList());
        QCOMPARE(browser.run("elements.status.textContent"), NastyTranslator::text());
        QVERIFY(html.contains(NastyTranslator::text().toHtmlEscaped().replace('%', "&#37;")));
        QVERIFY(!html.contains("<b>"));
    }

    // === QR code ===

    void qrCodeCanBeRead_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("short address") << "http://10.0.0.5:8080";
        QTest::newRow("with PIN") << "http://192.168.100.100:18080/#pin=12345678";
        QTest::newRow("accents") << QString::fromUtf8("Müller ✓");
        // Every size up to 41 modules, and different masks
        for (int length = 1; length <= 106; length += 5) {
            QString text;
            for (int i = 0; i < length; ++i)
                text += QChar('!' + (i * 7 + length) % 90);
            QTest::addRow("%d characters", length) << text;
        }
    }
    void qrCodeCanBeRead()
    {
        QFETCH(QString, text);
        for (int moduleSize : {1, 6}) {
            const QImage image = QrCode::generate(text, moduleSize, 4);
            QCOMPARE(readQr(modulesOf(image, moduleSize)), text.toUtf8());
        }
    }

    void qrCodeOfTheServer()
    {
        QCOMPARE(readQr(modulesOf(server->qrCode(6, 4), 6)), server->connectUrl().toUtf8());
        QVERIFY(server->connectUrl().endsWith("#pin=" + PIN));
        server->setPin(false, "");
        QCOMPARE(readQr(modulesOf(server->qrCode(6, 4), 6)), server->serverUrl().toUtf8());

        // For a check with an independent reader
        const QString folder = qEnvironmentVariable("CLARITY_QR_IMAGES");
        for (int length = folder.isEmpty() ? 3000 : 1; length < 2300; length += length < 60 ? 1 : 97) {
            QString text;
            for (int i = 0; i < length; ++i)
                text += QChar('a' + (i * i + length) % 26);
            QVERIFY(QrCode::generate(text, 4).save(QString("%1/%2.png").arg(folder, text.size() < 200 ? text : QString("n%1").arg(length))));
        }
    }

    void qrCodeOfImpossibleTexts()
    {
        QVERIFY(QrCode::generate("").isNull());
        QVERIFY(QrCode::generate(QString(5000, 'x')).isNull());
    }

private:
    std::unique_ptr<RemoteServer> server;
};

int main(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    // Looking up the system proxy takes a while for every connection
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    RemoteServerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "RemoteServerTest.moc"
