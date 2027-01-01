// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "RemoteServer.h"
#include "QrCode.h"
#include <QNetworkInterface>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QDebug>

namespace Clarity {

namespace {
// Constant-time string comparison so PIN checks don't leak
// length/prefix information through response timing.
bool constantTimeEquals(const QString& a, const QString& b)
{
    const QByteArray ba = a.toUtf8();
    const QByteArray bb = b.toUtf8();
    qsizetype diff = ba.size() ^ bb.size();
    const qsizetype len = qMax(ba.size(), bb.size());
    for (qsizetype i = 0; i < len; ++i) {
        const char ca = i < ba.size() ? ba.at(i) : 0;
        const char cb = i < bb.size() ? bb.at(i) : 0;
        diff |= (ca ^ cb);
    }
    return diff == 0;
}
} // namespace

RemoteServer::RemoteServer(quint16 port, QObject* parent)
    : QObject(parent)
    , m_port(port)
    , m_httpServer(new QTcpServer(this))
    , m_webSocketServer(new QWebSocketServer("Clarity Remote",
                                              QWebSocketServer::NonSecureMode, this))
{
    // HTTP server connections
    connect(m_httpServer, &QTcpServer::newConnection,
            this, &RemoteServer::onHttpConnection);

    // WebSocket server connections
    connect(m_webSocketServer, &QWebSocketServer::newConnection,
            this, &RemoteServer::onWebSocketConnection);

    connect(&m_pingTimer, &QTimer::timeout, this, &RemoteServer::pingClients);
}

RemoteServer::~RemoteServer()
{
    stop();
}

bool RemoteServer::start()
{
    if (isRunning()) {
        return true;
    }

    // The WebSocket server needs the next port
    if (m_port == 65535) {
        qWarning() << "RemoteServer: Port 65535 can't be used";
        return false;
    }

    // Start HTTP server
    if (!m_httpServer->listen(QHostAddress::Any, m_port)) {
        qWarning() << "RemoteServer: Failed to start HTTP server on port" << m_port
                   << ":" << m_httpServer->errorString();
        return false;
    }

    // Start WebSocket server on port + 1
    if (!m_webSocketServer->listen(QHostAddress::Any, m_port + 1)) {
        qWarning() << "RemoteServer: Failed to start WebSocket server on port" << (m_port + 1)
                   << ":" << m_webSocketServer->errorString();
        m_httpServer->close();
        return false;
    }

    qDebug() << "RemoteServer: Started on" << serverUrl();
    qDebug() << "RemoteServer: WebSocket on port" << (m_port + 1);
    m_pingTimer.start(m_pingIntervalMs);
    emit runningChanged(true);
    return true;
}

void RemoteServer::stop()
{
    // Close all WebSocket clients
    for (QWebSocket* client : m_webSocketClients) {
        client->close();
        client->deleteLater();
    }
    m_webSocketClients.clear();
    m_authenticatedClients.clear();
    m_unansweredPings.clear();
    m_pingTimer.stop();

    // Close all HTTP clients
    for (QTcpSocket* client : m_httpClients) {
        client->close();
        client->deleteLater();
    }
    m_httpClients.clear();
    m_httpBuffers.clear();
    m_pinAttempts.clear();

    // Stop servers
    if (m_webSocketServer->isListening()) {
        m_webSocketServer->close();
    }
    if (m_httpServer->isListening()) {
        m_httpServer->close();
    }

    qDebug() << "RemoteServer: Stopped";
    emit runningChanged(false);
}

bool RemoteServer::isRunning() const
{
    return m_httpServer->isListening();
}

QString RemoteServer::serverUrl() const
{
    QString ip = getLocalIpAddress();
    return QString("http://%1:%2").arg(ip).arg(m_port);
}

QString RemoteServer::connectUrl() const
{
    // The part after '#' stays in the browser: it is never sent over the
    // network. The page reads it, and then removes it from the address bar.
    return m_pinEnabled ? serverUrl() + "/#pin=" + m_pin : serverUrl();
}

QImage RemoteServer::qrCode(int moduleSize, int margin) const
{
    return QrCode::generate(connectUrl(), moduleSize, margin);
}

void RemoteServer::setPort(quint16 port)
{
    if (!isRunning()) {
        m_port = port;
    }
}

void RemoteServer::setPin(bool enabled, const QString& pin)
{
    bool pinChanged = (m_pinEnabled != enabled) || (m_pin != pin);
    m_pinEnabled = enabled;
    m_pin = pin;
    qDebug() << "RemoteServer: PIN protection" << (enabled ? "enabled" : "disabled");

    // If PIN settings changed, everyone has to log in again. This includes
    // clients that never logged in because no PIN was required until now.
    if (pinChanged && !m_webSocketClients.isEmpty()) {
        m_authenticatedClients.clear();
        qDebug() << "RemoteServer: Cleared authenticated clients due to PIN change";

        // Notify all connected clients to re-check authentication
        QJsonObject notification;
        notification["type"] = "authStatus";
        notification["pinRequired"] = m_pinEnabled;
        notification["authenticated"] = !m_pinEnabled;  // Only auto-authenticated if PIN disabled

        QByteArray message = QJsonDocument(notification).toJson(QJsonDocument::Compact);
        for (QWebSocket* client : m_webSocketClients) {
            client->sendTextMessage(QString::fromUtf8(message));
            // Slides were withheld if this client was still at the PIN prompt
            if (isAuthorized(client)) {
                client->sendTextMessage(QJsonDocument(stateJson()).toJson(QJsonDocument::Compact));
            }
        }
    }
}

QString RemoteServer::getLocalIpAddress() const
{
    // Find the best non-loopback IPv4 address, preferring real network interfaces
    // over virtual ones (e.g. Miracast, VPN, virtual display adapters)
    QString fallbackAddress;

    const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface& iface : interfaces) {
        // Skip interfaces that are down or loopback
        if (!(iface.flags() & QNetworkInterface::IsUp) ||
            (iface.flags() & QNetworkInterface::IsLoopBack)) {
            continue;
        }

        // Skip known virtual interface name patterns (case-insensitive)
        QString name = iface.name().toLower();
        QString humanName = iface.humanReadableName().toLower();

        // Check for virtual adapter patterns in the technical name
        bool isVirtualByName = name.contains("virtual") ||
                               name.contains("vethernet") ||
                               name.contains("vmnet") ||
                               name.contains("vmware") ||
                               name.contains("vbox") ||
                               name.contains("docker") ||
                               name.contains("br-") ||
                               name.contains("virbr") ||
                               name.contains("vnic") ||
                               name.contains("vpn") ||
                               name.contains("tap") ||
                               name.contains("tun");

        // Check for virtual adapter patterns in the human-readable name
        // This catches Windows adapters like "Microsoft Wi-Fi Direct Virtual Adapter"
        bool isVirtualByHumanName = humanName.contains("virtual") ||
                                    humanName.contains("wi-fi direct") ||
                                    humanName.contains("wifi direct") ||
                                    humanName.contains("direct virtual") ||
                                    humanName.contains("miracast") ||
                                    humanName.contains("hosted network") ||
                                    humanName.contains("loopback") ||
                                    humanName.contains("hyper-v") ||
                                    humanName.contains("vmware") ||
                                    humanName.contains("virtualbox") ||
                                    humanName.contains("vpn") ||
                                    humanName.contains("tunnel") ||
                                    humanName.contains("pseudo") ||
                                    humanName.contains("teredo");

        // Windows assigns "Local Area Connection* X" to Wi-Fi Direct adapters
        bool isWifiDirectConnection = humanName.contains("local area connection*");

        bool isVirtual = isVirtualByName || isVirtualByHumanName || isWifiDirectConnection;

        // Find the first IPv4 address on this interface
        const QList<QNetworkAddressEntry> entries = iface.addressEntries();
        for (const QNetworkAddressEntry& entry : entries) {
            QHostAddress addr = entry.ip();
            if (addr.protocol() != QAbstractSocket::IPv4Protocol || addr.isLoopback()) {
                continue;
            }

            if (!isVirtual) {
                return addr.toString();  // Preferred: real interface
            }

            if (fallbackAddress.isEmpty()) {
                fallbackAddress = addr.toString();  // Remember first virtual as fallback
            }
        }
    }

    return fallbackAddress.isEmpty() ? "127.0.0.1" : fallbackAddress;
}

bool RemoteServer::isAuthorized(QWebSocket* client) const
{
    return !m_pinEnabled || m_authenticatedClients.contains(client);
}

QJsonObject RemoteServer::stateJson() const
{
    QJsonObject json;
    json["type"] = "init";
    json["currentIndex"] = m_currentIndex;
    json["totalSlides"] = m_totalSlides;
    json["currentText"] = m_currentText;
    json["nextText"] = m_nextText;
    json["outputConnected"] = m_outputConnected;
    json["confidenceConnected"] = m_confidenceConnected;
    return json;
}

void RemoteServer::sendToAuthorized(const QJsonObject& json)
{
    const QString message = QJsonDocument(json).toJson(QJsonDocument::Compact);

    // A copy, because writing to a dead client can remove it from the list
    const QList<QWebSocket*> clients = m_webSocketClients;
    for (QWebSocket* client : clients) {
        if (m_webSocketClients.contains(client) && isAuthorized(client)) {
            client->sendTextMessage(message);
        }
    }
}

void RemoteServer::pingClients()
{
    // A phone that left the Wi-Fi never says so, and its place would stay taken
    const QList<QWebSocket*> clients = m_webSocketClients;
    for (QWebSocket* client : clients) {
        if (m_unansweredPings.contains(client)) {
            qDebug() << "RemoteServer: Client doesn't answer, disconnecting it";
            client->abort();
        } else {
            m_unansweredPings.insert(client);
            client->ping();
        }
    }
}

void RemoteServer::broadcastSlideUpdate(int currentIndex, int totalSlides,
                                        const QString& currentText, const QString& nextText)
{
    m_currentIndex = currentIndex;
    m_totalSlides = totalSlides;
    m_currentText = currentText;
    m_nextText = nextText;

    QJsonObject json;
    json["type"] = "slideUpdate";
    json["currentIndex"] = currentIndex;
    json["totalSlides"] = totalSlides;
    json["currentText"] = currentText;
    json["nextText"] = nextText;
    sendToAuthorized(json);
}

void RemoteServer::broadcastStatus(bool outputConnected, bool confidenceConnected)
{
    m_outputConnected = outputConnected;
    m_confidenceConnected = confidenceConnected;

    QJsonObject json;
    json["type"] = "status";
    json["outputConnected"] = outputConnected;
    json["confidenceConnected"] = confidenceConnected;
    sendToAuthorized(json);
}

void RemoteServer::onHttpConnection()
{
    QTcpSocket* client = m_httpServer->nextPendingConnection();
    if (!client) return;

    if (m_httpClients.size() >= MAX_HTTP_CLIENTS) {
        qWarning() << "RemoteServer: HTTP client limit reached, rejecting connection from"
                   << client->peerAddress().toString();
        client->close();
        client->deleteLater();
        return;
    }

    m_httpClients.append(client);
    connect(client, &QTcpSocket::readyRead, this, &RemoteServer::onHttpReadyRead);
    connect(client, &QTcpSocket::disconnected, this, &RemoteServer::onHttpDisconnected);

    // Browsers open spare connections, which would use up the limit
    QTimer::singleShot(m_httpTimeoutMs, client, &QTcpSocket::abort);
}

void RemoteServer::onHttpReadyRead()
{
    QTcpSocket* client = qobject_cast<QTcpSocket*>(sender());
    if (!client) return;

    // Accumulate until the request headers are complete; requests may
    // arrive split across multiple TCP segments.
    QByteArray& buffer = m_httpBuffers[client];
    buffer.append(client->readAll());

    if (buffer.size() > MAX_HTTP_REQUEST_SIZE) {
        qWarning() << "RemoteServer: Oversized HTTP request from"
                   << client->peerAddress().toString() << "- closing connection";
        m_httpBuffers.remove(client);
        client->close();
        return;
    }

    if (!buffer.contains("\r\n\r\n")) {
        return;  // Headers not complete yet
    }

    QByteArray request = buffer;
    m_httpBuffers.remove(client);
    handleHttpRequest(client, request);
}

void RemoteServer::onHttpDisconnected()
{
    QTcpSocket* client = qobject_cast<QTcpSocket*>(sender());
    if (client) {
        m_httpClients.removeAll(client);
        m_httpBuffers.remove(client);
        client->deleteLater();
    }
}

void RemoteServer::handleHttpRequest(QTcpSocket* client, const QByteArray& request)
{
    // Parse request line
    QString requestStr = QString::fromUtf8(request);
    QStringList lines = requestStr.split("\r\n");
    if (lines.isEmpty()) {
        client->close();
        return;
    }

    QStringList requestLine = lines.first().split(" ");
    if (requestLine.size() < 2) {
        client->close();
        return;
    }

    QString method = requestLine[0];
    QString path = requestLine[1];

    QByteArray response;
    QByteArray body;
    QString contentType = "text/html; charset=utf-8";

    // Only static GET resources are served
    if (method != "GET" || !(path == "/" || path == "/index.html" ||
                             path == "/style.css" || path == "/app.js")) {
        body = "<!DOCTYPE html><html><body><h1>404 Not Found</h1></body></html>";
        response = "HTTP/1.1 404 Not Found\r\n";
        response += "Content-Type: text/html\r\n";
        response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
        response += "X-Content-Type-Options: nosniff\r\n";
        response += "Connection: close\r\n\r\n";
        response += body;
        client->write(response);
        client->flush();
        client->close();
        return;
    }

    if (path == "/" || path == "/index.html") {
        body = getIndexHtml();
    } else if (path == "/style.css") {
        body = getStyleCss();
        contentType = "text/css; charset=utf-8";
    } else {
        body = getAppJs();
        contentType = "application/javascript; charset=utf-8";
    }

    // Build response
    response = "HTTP/1.1 200 OK\r\n";
    response += "Content-Type: " + contentType.toUtf8() + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "X-Content-Type-Options: nosniff\r\n";
    response += "X-Frame-Options: DENY\r\n";
    response += "Connection: close\r\n";
    response += "Cache-Control: no-cache\r\n\r\n";
    response += body;

    client->write(response);
    client->flush();
    client->close();
}

void RemoteServer::onWebSocketConnection()
{
    QWebSocket* client = m_webSocketServer->nextPendingConnection();
    if (!client) return;

    if (m_webSocketClients.size() >= MAX_WS_CLIENTS) {
        qWarning() << "RemoteServer: WebSocket client limit reached, rejecting"
                   << client->peerAddress().toString();
        client->close();
        client->deleteLater();
        return;
    }

    // Reject cross-site WebSocket connections: browsers send the page's
    // origin, which must be our own HTTP server (same address as this
    // connection, and our port). Non-browser clients send no origin and are
    // allowed.
    const QString origin = client->origin();
    if (!origin.isEmpty()) {
        const QUrl originUrl(origin);
        const int originPort = originUrl.port(80);
        if (originPort != m_port || originUrl.host() != client->requestUrl().host()) {
            qWarning() << "RemoteServer: Rejecting WebSocket connection with foreign origin"
                       << origin << "from" << client->peerAddress().toString();
            client->close();
            client->deleteLater();
            return;
        }
    }

    // Longer messages end the connection, instead of filling the memory
    client->setMaxAllowedIncomingFrameSize(MAX_WS_MESSAGE_SIZE);
    client->setMaxAllowedIncomingMessageSize(MAX_WS_MESSAGE_SIZE);

    m_webSocketClients.append(client);
    // Cut the connection at the first error. Otherwise Qt takes whatever follows
    // for more and more errors, which would freeze the whole program.
    connect(client, &QWebSocket::aboutToClose, this, [client] {
        if (client->closeCode() != QWebSocketProtocol::CloseCodeNormal)
            client->abort();
    }, Qt::SingleShotConnection);
    connect(client, &QWebSocket::pong, this, [this, client] { m_unansweredPings.remove(client); });
    connect(client, &QWebSocket::textMessageReceived,
            this, &RemoteServer::onWebSocketTextMessage);
    connect(client, &QWebSocket::disconnected,
            this, &RemoteServer::onWebSocketDisconnected);

    qDebug() << "RemoteServer: Client connected from" << client->peerAddress().toString();
    emit clientConnected();

    // Send current state to the new client only if no PIN is required;
    // otherwise slide content is withheld until authentication succeeds.
    if (isAuthorized(client)) {
        client->sendTextMessage(QJsonDocument(stateJson()).toJson(QJsonDocument::Compact));
    }
}

void RemoteServer::onWebSocketTextMessage(const QString& message)
{
    QWebSocket* client = qobject_cast<QWebSocket*>(sender());
    if (!client) return;

    QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8());
    if (!doc.isObject()) return;

    QJsonObject json = doc.object();
    QString type = json["type"].toString();

    // Handle PIN authentication
    if (type == "auth") {
        QString pin = json["pin"].toString();
        QJsonObject response;
        response["type"] = "authResponse";

        const QString peer = client->peerAddress().toString();
        const QDateTime now = QDateTime::currentDateTimeUtc();

        // Prune expired lockout entries so the table can't grow unbounded
        for (auto it = m_pinAttempts.begin(); it != m_pinAttempts.end();) {
            if (it.value().lockedUntil.isValid() && now >= it.value().lockedUntil) {
                it = m_pinAttempts.erase(it);
            } else {
                ++it;
            }
        }

        PinAttempts& attempts = m_pinAttempts[peer];

        if (attempts.lockedUntil.isValid() && now < attempts.lockedUntil) {
            response["success"] = false;
            response["pinRequired"] = true;
            response["error"] = "Too many attempts. Try again later.";
            response["lockedOut"] = true;   // says nothing about whether the PIN was right
            qWarning() << "RemoteServer: PIN attempt from locked-out peer" << peer;
            client->sendTextMessage(QJsonDocument(response).toJson(QJsonDocument::Compact));
            return;
        }

        if (!m_pinEnabled) {
            // No PIN required, auto-authenticate
            if (!m_authenticatedClients.contains(client)) {
                m_authenticatedClients.append(client);
            }
            response["success"] = true;
            response["pinRequired"] = false;
        } else if (!m_pin.isEmpty() && constantTimeEquals(pin, m_pin)) {
            // Correct PIN
            if (!m_authenticatedClients.contains(client)) {
                m_authenticatedClients.append(client);
            }
            m_pinAttempts.remove(peer);
            response["success"] = true;
            response["pinRequired"] = true;
            qDebug() << "RemoteServer: Client authenticated with PIN";
        } else {
            // Wrong PIN
            attempts.failures++;
            if (attempts.failures >= MAX_PIN_FAILURES) {
                attempts.lockedUntil = now.addMSecs(m_pinLockoutMs);
                attempts.failures = 0;
                qWarning() << "RemoteServer: Peer" << peer << "locked out for"
                           << m_pinLockoutMs / 1000 << "seconds after repeated PIN failures";
            }
            response["success"] = false;
            response["pinRequired"] = true;
            response["error"] = "Incorrect PIN";
            qDebug() << "RemoteServer: Client failed PIN authentication";
        }

        client->sendTextMessage(QJsonDocument(response).toJson(QJsonDocument::Compact));

        // Now that the client is authenticated, deliver the current state
        // that was withheld at connection time.
        if (response["success"].toBool()) {
            client->sendTextMessage(QJsonDocument(stateJson()).toJson(QJsonDocument::Compact));
        }
        return;
    }

    // Handle PIN requirement check
    if (type == "checkAuth") {
        QJsonObject response;
        response["type"] = "authStatus";
        response["pinRequired"] = m_pinEnabled;
        response["authenticated"] = !m_pinEnabled || m_authenticatedClients.contains(client);
        client->sendTextMessage(QJsonDocument(response).toJson(QJsonDocument::Compact));
        return;
    }

    // For navigation actions, check if client is authenticated
    QString action = json["action"].toString();
    if (!action.isEmpty()) {
        // Check authentication if PIN is enabled
        if (m_pinEnabled && !m_authenticatedClients.contains(client)) {
            qDebug() << "RemoteServer: Unauthenticated client attempted action:" << action;
            QJsonObject response;
            response["type"] = "error";
            response["error"] = "Authentication required";
            client->sendTextMessage(QJsonDocument(response).toJson(QJsonDocument::Compact));
            return;
        }

        qDebug() << "RemoteServer: Navigation requested:" << action;
        emit navigationRequested(action);
    }
}

void RemoteServer::onWebSocketDisconnected()
{
    QWebSocket* client = qobject_cast<QWebSocket*>(sender());
    if (client) {
        qDebug() << "RemoteServer: Client disconnected";
        m_webSocketClients.removeAll(client);
        m_authenticatedClients.removeAll(client);
        m_unansweredPings.remove(client);
        client->deleteLater();
        emit clientDisconnected();
    }
}

QByteArray RemoteServer::getIndexHtml()
{
    // A translation may contain characters with a meaning in HTML, and a '%'
    // would be taken for the next placeholder
    const auto tr = [](const char* text) {
        return RemoteServer::tr(text).toHtmlEscaped().replace('%', "&#37;");
    };

    // Build HTML with translated strings
    QString html = QString(R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
    <meta name="apple-mobile-web-app-capable" content="yes">
    <meta name="mobile-web-app-capable" content="yes">
    <title>%1</title>
    <link rel="stylesheet" href="/style.css">
</head>
<body>
    <!-- PIN Entry Dialog -->
    <div id="pinOverlay" class="pin-overlay" style="display: none;">
        <div class="pin-dialog">
            <h2>%2</h2>
            <p>%3</p>
            <input type="password" id="pinInput" class="pin-input" maxlength="8"
                   pattern="[0-9]*" inputmode="numeric" placeholder="%4">
            <div id="pinError" class="pin-error" style="display: none;">%5</div>
            <button id="pinSubmit" class="pin-submit" onclick="submitPin()">%6</button>
        </div>
    </div>

    <div id="mainContent" class="container">
        <header>
            <h1>%1</h1>
            <div id="status" class="status disconnected">%7</div>
        </header>

        <div class="slide-info">
            <div class="slide-counter">
                <span id="currentNum">-</span> / <span id="totalNum">-</span>
            </div>
        </div>

        <div class="preview-section">
            <div class="preview-card current">
                <div class="preview-label">%8</div>
                <div id="currentSlide" class="preview-content">-</div>
            </div>
            <div class="preview-card next">
                <div class="preview-label">%9</div>
                <div id="nextSlide" class="preview-content">-</div>
            </div>
        </div>

        <div class="controls">
            <div class="nav-row">
                <button id="prevBtn" class="nav-btn" onclick="send('prev')">
                    <span class="arrow">&#9664;</span>
                    <span class="label">%10</span>
                </button>
                <button id="nextBtn" class="nav-btn primary" onclick="send('next')">
                    <span class="label">%11</span>
                    <span class="arrow">&#9654;</span>
                </button>
            </div>
            <div class="action-row">
                <button class="action-btn" onclick="send('first')">%12</button>
                <button class="action-btn" onclick="send('last')">%13</button>
                <button class="action-btn warning" onclick="send('black')">%14</button>
                <button class="action-btn" onclick="send('clear')">%15</button>
            </div>
        </div>

        <div class="connection-info">
            <div class="conn-item">
                <span class="conn-label">%16</span>
                <span id="outputStatus" class="conn-status off">-</span>
            </div>
            <div class="conn-item">
                <span class="conn-label">%17</span>
                <span id="confStatus" class="conn-status off">-</span>
            </div>
        </div>
    </div>
    <script src="/app.js"></script>
</body>
</html>)HTML")
        .arg(tr("Clarity Remote"))           // %1 - Title
        .arg(tr("Enter PIN"))                // %2 - PIN dialog title
        .arg(tr("A PIN is required to access the remote control."))  // %3
        .arg(tr("Enter PIN"))                // %4 - PIN placeholder
        .arg(tr("Incorrect PIN"))            // %5 - PIN error
        .arg(tr("Connect"))                  // %6 - Connect button
        .arg(tr("Connecting..."))            // %7 - Status
        .arg(tr("Current Slide"))            // %8 - Current slide label
        .arg(tr("Next Slide"))               // %9 - Next slide label
        .arg(tr("Previous"))                 // %10 - Previous button
        .arg(tr("Next"))                     // %11 - Next button
        .arg(tr("First"))                    // %12 - First button
        .arg(tr("Last"))                     // %13 - Last button
        .arg(tr("Black"))                    // %14 - Black button
        .arg(tr("Clear"))                    // %15 - Clear button
        .arg(tr("Output:"))                  // %16 - Output label
        .arg(tr("Confidence:"));             // %17 - Confidence label

    return html.toUtf8();
}

QByteArray RemoteServer::getStyleCss()
{
    return R"CSS(* {
    box-sizing: border-box;
    margin: 0;
    padding: 0;
}

body {
    font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, Oxygen, Ubuntu, sans-serif;
    background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
    color: #ffffff;
    min-height: 100vh;
    overflow-x: hidden;
}

/* PIN Overlay Styles */
.pin-overlay {
    position: fixed;
    top: 0;
    left: 0;
    right: 0;
    bottom: 0;
    background: rgba(0, 0, 0, 0.9);
    display: flex;
    align-items: center;
    justify-content: center;
    z-index: 1000;
}

.pin-dialog {
    background: linear-gradient(135deg, #1a1a2e 0%, #16213e 100%);
    border-radius: 16px;
    padding: 32px;
    max-width: 320px;
    width: 90%;
    text-align: center;
    box-shadow: 0 8px 32px rgba(0, 0, 0, 0.5);
    border: 1px solid rgba(255, 255, 255, 0.1);
}

.pin-dialog h2 {
    font-size: 22px;
    margin-bottom: 12px;
    background: linear-gradient(90deg, #667eea, #764ba2);
    -webkit-background-clip: text;
    -webkit-text-fill-color: transparent;
    background-clip: text;
}

.pin-dialog p {
    color: #9ca3af;
    font-size: 14px;
    margin-bottom: 20px;
}

.pin-input {
    width: 100%;
    padding: 16px;
    font-size: 24px;
    text-align: center;
    letter-spacing: 8px;
    background: rgba(255, 255, 255, 0.1);
    border: 2px solid rgba(255, 255, 255, 0.2);
    border-radius: 12px;
    color: #ffffff;
    outline: none;
    transition: border-color 0.2s;
}

.pin-input:focus {
    border-color: #667eea;
}

.pin-input::placeholder {
    letter-spacing: normal;
    font-size: 16px;
}

.pin-error {
    color: #ef4444;
    font-size: 14px;
    margin-top: 12px;
}

.pin-submit {
    width: 100%;
    padding: 14px;
    margin-top: 20px;
    font-size: 16px;
    font-weight: 600;
    color: #ffffff;
    background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
    border: none;
    border-radius: 12px;
    cursor: pointer;
    transition: transform 0.1s, opacity 0.2s;
}

.pin-submit:hover {
    opacity: 0.9;
}

.pin-submit:active {
    transform: scale(0.98);
}

.container {
    max-width: 500px;
    margin: 0 auto;
    padding: 20px;
    min-height: 100vh;
    display: flex;
    flex-direction: column;
}

header {
    text-align: center;
    margin-bottom: 20px;
}

header h1 {
    font-size: 24px;
    font-weight: 600;
    margin-bottom: 8px;
    background: linear-gradient(90deg, #667eea, #764ba2);
    -webkit-background-clip: text;
    -webkit-text-fill-color: transparent;
    background-clip: text;
}

.status {
    font-size: 12px;
    padding: 4px 12px;
    border-radius: 12px;
    display: inline-block;
}

.status.connected {
    background: rgba(16, 185, 129, 0.2);
    color: #10b981;
}

.status.disconnected {
    background: rgba(239, 68, 68, 0.2);
    color: #ef4444;
}

.slide-info {
    text-align: center;
    margin-bottom: 15px;
}

.slide-counter {
    font-size: 32px;
    font-weight: 700;
    color: #a5b4fc;
}

.preview-section {
    display: flex;
    flex-direction: column;
    gap: 12px;
    margin-bottom: 20px;
    flex: 1;
}

.preview-card {
    background: rgba(255, 255, 255, 0.05);
    border-radius: 12px;
    padding: 12px;
    border: 1px solid rgba(255, 255, 255, 0.1);
}

.preview-card.current {
    border-color: rgba(102, 126, 234, 0.5);
}

.preview-label {
    font-size: 11px;
    text-transform: uppercase;
    letter-spacing: 1px;
    color: #9ca3af;
    margin-bottom: 8px;
}

.preview-content {
    font-size: 14px;
    line-height: 1.5;
    color: #e5e7eb;
    min-height: 60px;
    max-height: 100px;
    overflow-y: auto;
    white-space: pre-wrap;
    word-break: break-word;
}

.controls {
    margin-bottom: 20px;
}

.nav-row {
    display: flex;
    gap: 12px;
    margin-bottom: 12px;
}

button {
    touch-action: manipulation;
}

.nav-btn {
    flex: 1;
    display: flex;
    align-items: center;
    justify-content: center;
    gap: 8px;
    padding: 18px 20px;
    border: none;
    border-radius: 12px;
    font-size: 16px;
    font-weight: 600;
    cursor: pointer;
    background: rgba(255, 255, 255, 0.1);
    color: #ffffff;
    transition: all 0.2s ease;
}

.nav-btn:active {
    transform: scale(0.97);
}

.nav-btn.primary {
    background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
}

.nav-btn .arrow {
    font-size: 20px;
}

.action-row {
    display: grid;
    grid-template-columns: repeat(4, 1fr);
    gap: 8px;
}

.action-btn {
    padding: 12px 8px;
    border: none;
    border-radius: 8px;
    font-size: 13px;
    font-weight: 500;
    cursor: pointer;
    background: rgba(255, 255, 255, 0.08);
    color: #d1d5db;
    transition: all 0.2s ease;
}

.action-btn:active {
    transform: scale(0.95);
    background: rgba(255, 255, 255, 0.15);
}

.action-btn.warning {
    background: rgba(239, 68, 68, 0.2);
    color: #fca5a5;
}

.connection-info {
    display: flex;
    justify-content: center;
    gap: 20px;
    padding-top: 15px;
    border-top: 1px solid rgba(255, 255, 255, 0.1);
}

.conn-item {
    font-size: 12px;
    display: flex;
    align-items: center;
    gap: 6px;
}

.conn-label {
    color: #9ca3af;
}

.conn-status {
    padding: 2px 8px;
    border-radius: 4px;
    font-weight: 500;
}

.conn-status.on {
    background: rgba(16, 185, 129, 0.2);
    color: #10b981;
}

.conn-status.off {
    background: rgba(107, 114, 128, 0.2);
    color: #9ca3af;
}

@media (max-height: 600px) {
    .preview-content {
        min-height: 40px;
        max-height: 60px;
    }
    .nav-btn {
        padding: 14px 16px;
    }
}
)CSS";
}

QByteArray RemoteServer::getAppJs()
{
    // Get WebSocket port (HTTP port + 1)
    QString wsPort = QString::number(m_port + 1);

    // As JSON, so that quotes in a translation can't break the script
    const QJsonObject i18n{
        {"connected", tr("Connected")},
        {"disconnected", tr("Disconnected")},
        {"noSlide", tr("(No slide)")},
        {"endOfPresentation", tr("(End of presentation)")},
        {"incorrectPin", tr("Incorrect PIN")},
        {"lockedOut", tr("Too many attempts. Try again in a minute.")},
        {"off", tr("Off")}};

    // Build JavaScript with translated strings
    QString js = QString(R"JS(
// Translated strings injected from server
const i18n = %1;

let ws = null;
let reconnectTimer = null;
let authenticated = false;

// The PIN is remembered on this device. Phones drop the connection whenever
// their screen turns off, and nobody can retype a PIN in the middle of a song.
// Storage can be unavailable (private browsing); the PIN then lasts until the
// page is closed.
let rememberedPin = null;
try { rememberedPin = localStorage.getItem('pin'); } catch (e) {}

function rememberPin(pin) {
    rememberedPin = pin;
    try {
        if (pin) localStorage.setItem('pin', pin);
        else localStorage.removeItem('pin');
    } catch (e) {}
}

// The QR code puts the PIN after the '#'. Take it out of the address bar, so
// that it isn't passed on with a shared link or seen over someone's shoulder.
function takePinFromAddress() {
    const match = location.hash.match(/^#pin=([0-9]+)$/);
    if (!match) return false;
    rememberPin(match[1]);
    history.replaceState(null, '', location.pathname);
    return true;
}
takePinFromAddress();

// Scanning a new code while the page is open changes the address only
window.addEventListener('hashchange', function() {
    if (takePinFromAddress()) logIn(rememberedPin);
});

let lastPin = null;   // the one waiting for an answer

function logIn(pin) {
    if (ws && ws.readyState === WebSocket.OPEN) {
        lastPin = pin;
        ws.send(JSON.stringify({ type: 'auth', pin: pin }));
    }
}

function connect() {
    const wsUrl = 'ws://' + location.hostname + ':%2';
    ws = new WebSocket(wsUrl);

    ws.onopen = function() {
        // Check if PIN is required
        ws.send(JSON.stringify({ type: 'checkAuth' }));
    };

    ws.onclose = function() {
        document.getElementById('status').className = 'status disconnected';
        document.getElementById('status').textContent = i18n.disconnected;
        authenticated = false;
        // Reconnect after 2 seconds
        if (!reconnectTimer) {
            reconnectTimer = setTimeout(function() {
                reconnectTimer = null;   // the next failure needs a new one
                connect();
            }, 2000);
        }
    };

    ws.onerror = function() {
        ws.close();
    };

    ws.onmessage = function(event) {
        const data = JSON.parse(event.data);
        handleMessage(data);
    };
}

function handleMessage(data) {
    // Handle authentication status check response
    if (data.type === 'authStatus') {
        if (data.pinRequired && !data.authenticated) {
            authenticated = false;
            if (rememberedPin) logIn(rememberedPin);
            else showPinDialog();
        } else {
            hidePinDialog();
            authenticated = true;
            document.getElementById('status').className = 'status connected';
            document.getElementById('status').textContent = i18n.connected;
        }
        return;
    }

    // Handle authentication response
    if (data.type === 'authResponse') {
        if (data.success) {
            if (data.pinRequired) rememberPin(lastPin);
            hidePinDialog();
            authenticated = true;
            document.getElementById('status').className = 'status connected';
            document.getElementById('status').textContent = i18n.connected;
        } else {
            // A remembered PIN fails once it was changed in Clarity: ask for
            // the new one. During a lockout it may still be the right one.
            if (!data.lockedOut) rememberPin(null);
            showPinDialog();
            document.getElementById('pinError').style.display = 'block';
            document.getElementById('pinError').textContent =
                data.lockedOut ? i18n.lockedOut : i18n.incorrectPin;
            document.getElementById('pinInput').value = '';
            document.getElementById('pinInput').focus();
        }
        return;
    }

    // Handle error (e.g., auth required)
    if (data.type === 'error') {
        if (data.error === 'Authentication required') {
            showPinDialog();
        }
        return;
    }

    if (data.type === 'init' || data.type === 'slideUpdate') {
        document.getElementById('currentNum').textContent =
            data.totalSlides > 0 ? (data.currentIndex + 1) : '-';
        document.getElementById('totalNum').textContent =
            data.totalSlides > 0 ? data.totalSlides : '-';
        document.getElementById('currentSlide').textContent =
            data.currentText || i18n.noSlide;
        document.getElementById('nextSlide').textContent =
            data.nextText || i18n.endOfPresentation;
    }

    if (data.type === 'init' || data.type === 'status') {
        const outputEl = document.getElementById('outputStatus');
        outputEl.textContent = data.outputConnected ? i18n.connected : i18n.off;
        outputEl.className = 'conn-status ' + (data.outputConnected ? 'on' : 'off');

        const confEl = document.getElementById('confStatus');
        confEl.textContent = data.confidenceConnected ? i18n.connected : i18n.off;
        confEl.className = 'conn-status ' + (data.confidenceConnected ? 'on' : 'off');
    }
}

function showPinDialog() {
    document.getElementById('pinOverlay').style.display = 'flex';
    document.getElementById('mainContent').style.display = 'none';
    document.getElementById('pinInput').focus();
}

function hidePinDialog() {
    document.getElementById('pinOverlay').style.display = 'none';
    document.getElementById('mainContent').style.display = 'flex';
    document.getElementById('pinError').style.display = 'none';
}

function submitPin() {
    const pin = document.getElementById('pinInput').value;
    if (pin) {
        document.getElementById('pinError').style.display = 'none';
        logIn(pin);
    }
}

// Handle Enter key in PIN input
document.addEventListener('keydown', function(e) {
    if (e.key === 'Enter' && document.getElementById('pinOverlay').style.display === 'flex') {
        submitPin();
    }
});

function send(action) {
    if (ws && ws.readyState === WebSocket.OPEN) {
        ws.send(JSON.stringify({ action: action }));
    }
}

// Use event delegation for button clicks with visual feedback
document.addEventListener('click', function(e) {
    const btn = e.target.closest('button');
    if (btn) {
        btn.style.opacity = '0.7';
        setTimeout(function() { btn.style.opacity = '1'; }, 100);
    }
});

// Start connection
connect();
)JS")
        .arg(QString::fromUtf8(QJsonDocument(i18n).toJson(QJsonDocument::Compact)), wsPort);

    return js.toUtf8();
}

} // namespace Clarity
