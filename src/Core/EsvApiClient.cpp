// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "EsvApiClient.h"
#include <QNetworkRequest>
#include <QUrlQuery>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QDebug>

namespace Clarity {

EsvApiClient::EsvApiClient(QObject* parent)
    : QObject(parent)
    , m_networkManager(new QNetworkAccessManager(this))
    , m_baseUrl(QStringLiteral("https://api.esv.org/v3/passage/text/"))
    , m_cachedVerseCount(0)
{
}

void EsvApiClient::setApiKey(const QString& key)
{
    m_apiKey = key.trimmed();
}

void EsvApiClient::fetchPassage(const QString& reference)
{
    if (!hasApiKey()) {
        emit fetchError(tr("No ESV API key configured. Please set your API key in Settings > Bible."));
        return;
    }

    if (reference.trimmed().isEmpty()) {
        emit fetchError(tr("No reference provided."));
        return;
    }

    // Build the request URL with query parameters
    QUrl url(m_baseUrl);
    QUrlQuery query;
    query.addQueryItem("q", reference.trimmed());
    query.addQueryItem("include-passage-references", "false");
    query.addQueryItem("include-verse-numbers", "true");
    query.addQueryItem("include-footnotes", "false");
    query.addQueryItem("include-footnote-body", "false");
    query.addQueryItem("include-headings", "false");
    query.addQueryItem("include-short-copyright", "true");
    query.addQueryItem("indent-poetry", "false");
    query.addQueryItem("indent-paragraphs", "0");
    query.addQueryItem("indent-declares", "0");
    query.addQueryItem("indent-psalm-doxology", "0");
    url.setQuery(query);

    // Build the request with authorization header
    QNetworkRequest request(url);
    request.setRawHeader("Authorization", QStringLiteral("Token %1").arg(m_apiKey).toUtf8());

    qDebug() << "EsvApiClient: Fetching passage:" << reference;
    request.setTransferTimeout(m_timeoutMs);
    cancel();
    QNetworkReply* reply = m_networkManager->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { onNetworkReply(reply); });
}

void EsvApiClient::cancel()
{
    if (!m_reply)
        return;
    m_reply->disconnect(this);
    m_reply->abort();
    m_reply->deleteLater();
    m_reply = nullptr;
}

bool EsvApiClient::wouldExceedCacheLimit(int additionalVerses) const
{
    return (m_cachedVerseCount + additionalVerses) > MAX_CACHED_VERSES;
}

void EsvApiClient::onNetworkReply(QNetworkReply* reply)
{
    reply->deleteLater();
    m_reply = nullptr;

    if (reply->error() != QNetworkReply::NoError) {
        QString errorMsg;
        int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

        if (statusCode == 401 || statusCode == 403) {
            errorMsg = tr("ESV API authentication failed. Please check your API key in Settings > Bible.");
        } else if (statusCode == 429) {
            errorMsg = tr("ESV API rate limit exceeded. Please wait before making more requests.");
        } else if (statusCode == 0) {   // no answer at all
            errorMsg = tr("Could not connect to the ESV API. Please check your internet connection.");
        } else {
            errorMsg = tr("ESV API error: %1 (HTTP %2)").arg(reply->errorString()).arg(statusCode);
        }

        qWarning() << "EsvApiClient: Network error:" << reply->errorString() << "HTTP" << statusCode;
        emit fetchError(errorMsg);
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (!doc.isObject()) {
        qWarning() << "EsvApiClient: JSON parse error:" << parseError.errorString();
        emit fetchError(tr("The ESV API sent an unexpected answer. If this network asks you to sign in, "
                           "open a web browser and do that first."));
        return;
    }
    EsvPassage passage = parseResponse(doc.object());

    if (passage.isValid()) {
        qDebug() << "EsvApiClient: Fetched" << passage.verseCount << "verses for" << passage.canonical;
        emit passageFetched(passage);
    } else {
        emit fetchError(tr("No passage found for the given reference. Please check the reference format."));
    }
}

EsvPassage EsvApiClient::parseResponse(const QJsonObject& root) const
{
    EsvPassage passage;

    passage.canonical = root["canonical"].toString();

    // Extract the passage text from the "passages" array
    QJsonArray passages = root["passages"].toArray();
    if (passages.isEmpty()) {
        qWarning() << "EsvApiClient: No passages in response";
        return passage;
    }

    // Combine all passages (usually just one)
    QStringList passageTexts;
    for (const QJsonValue& val : passages) {
        passageTexts.append(val.toString());
    }
    passage.fullText = passageTexts.join("\n\n");

    // Trim whitespace from the full text
    passage.fullText = passage.fullText.trimmed();

    // Extract copyright from the end of the text (ESV includes "(ESV)" marker)
    passage.copyright = QStringLiteral("Scripture quotations are from the ESV\u00AE Bible "
        "(The Holy Bible, English Standard Version\u00AE), "
        "\u00A9 2001 by Crossway, a publishing ministry of Good News Publishers.");

    // Parse individual verses from the text
    passage.verses = parseVerses(passage.fullText);
    passage.verseCount = passage.verses.count();

    return passage;
}

QList<EsvVerse> EsvApiClient::parseVerses(const QString& passageText) const
{
    QList<EsvVerse> verses;

    // The ESV API with include-verse-numbers=true produces text like:
    // "[16] For God so loved the world... [17] For God did not send..."
    // We split on the [N] markers to extract individual verses.
    // In case it numbers the first verse of a chapter "[6:1]", allow that too.
    static const QRegularExpression versePattern(R"(\[(?:\d+:)?(\d+)\]\s*)");

    QList<QRegularExpressionMatch> markers;
    QRegularExpressionMatchIterator it = versePattern.globalMatch(passageText);
    while (it.hasNext())
        markers.append(it.next());

    // Extract text between consecutive markers
    for (int i = 0; i < markers.count(); ++i) {
        EsvVerse verse;
        verse.number = markers[i].captured(1).toInt();

        const qsizetype start = markers[i].capturedEnd();
        const qsizetype end = i + 1 < markers.count() ? markers[i + 1].capturedStart()
                                                      : passageText.length();
        verse.text = passageText.mid(start, end - start).trimmed();

        // Remove trailing "(ESV)" copyright marker if present on last verse
        if (verse.text.endsWith("(ESV)")) {
            verse.text.chop(5);
            verse.text = verse.text.trimmed();
        }

        if (!verse.text.isEmpty()) {
            verses.append(verse);
        }
    }

    // If no verse markers found, treat entire text as a single verse
    if (verses.isEmpty() && !passageText.trimmed().isEmpty()) {
        EsvVerse verse;
        verse.number = 1;
        verse.text = passageText.trimmed();
        if (verse.text.endsWith("(ESV)")) {
            verse.text.chop(5);
            verse.text = verse.text.trimmed();
        }
        verses.append(verse);
    }

    return verses;
}

} // namespace Clarity
