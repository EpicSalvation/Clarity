// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "ApiBibleClient.h"
#include "VerseReferences.h"
#include <QNetworkRequest>
#include <QUrlQuery>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QDebug>
#include <QHash>

namespace Clarity {

namespace {

/// Replaces "&amp;", "&#8217;" and so on
QString decodeEntities(const QString& text)
{
    static const QHash<QString, QString> named{
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "},
        {"ndash", QChar(0x2013)}, {"mdash", QChar(0x2014)}, {"hellip", QChar(0x2026)},
        {"lsquo", QChar(0x2018)}, {"rsquo", QChar(0x2019)},
        {"ldquo", QChar(0x201C)}, {"rdquo", QChar(0x201D)}};
    static const QRegularExpression pattern("&(?:#(\\d+)|#[xX]([0-9a-fA-F]+)|(\\w+));");

    QString result;
    qsizetype done = 0;
    QRegularExpressionMatchIterator it = pattern.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        result += text.mid(done, match.capturedStart() - done);
        done = match.capturedEnd();
        const char32_t code = match.hasCaptured(1) ? match.captured(1).toUInt()
                                                   : match.captured(2).toUInt(nullptr, 16);
        if (match.hasCaptured(3))
            result += named.value(match.captured(3), match.captured());
        else if (code > 0 && code <= 0x10FFFF)
            result += QString::fromUcs4(&code, 1);
    }
    return result + text.mid(done);
}

/// Collects the text of one verse, as plain text and with red letters
class VerseBuilder {
public:
    explicit VerseBuilder(int number) { m_verse.number = number; }

    void addText(const QString& text, bool red)
    {
        for (const QChar c : text) {
            if (c.isSpace()) {
                // Of several spaces and line breaks, one remains
                if (m_gap != '\n')
                    m_gap = ' ';
                continue;
            }
            const bool lineBreak = m_gap == '\n';
            if (!m_gap.isNull() && !m_verse.text.isEmpty()) {
                if (!red)
                    setRed(false);
                m_verse.text += m_gap;
                m_rich += lineBreak ? QStringLiteral("<br/>") : QStringLiteral(" ");
            }
            m_gap = QChar();
            setRed(red);
            m_verse.text += c;
            m_rich += QString(c).toHtmlEscaped();
        }
    }
    void addLineBreak() { m_gap = '\n'; }

    ApiBibleVerse verse()
    {
        setRed(false);
        // Without red letters, the plain text is enough
        m_verse.richText = m_hasRed ? m_rich : QString();
        return m_verse;
    }

private:
    void setRed(bool red)
    {
        if (red == m_red)
            return;
        m_rich += red ? QStringLiteral("<span class=\"jesus\">") : QStringLiteral("</span>");
        m_red = red;
        m_hasRed = m_hasRed || red;
    }

    ApiBibleVerse m_verse;
    QString m_rich;
    QChar m_gap;            ///< Space or line break not yet added (null: none)
    bool m_red = false;
    bool m_hasRed = false;
};

/**
 * Splits the HTML of a passage into verses.
 *
 * Example: <p class="p"><span data-number="16" class="v">16</span><span
 * class="wj">For God so loved the world</span></p>
 * "wj" marks the words of Jesus. The names are those of the USX format.
 */
QList<ApiBibleVerse> parseContent(const QString& html)
{
    // Headings, psalm titles, speakers, parallel passages, notes
    static const QRegularExpression leftOut(
        "^(?:m?[st]\\d?|is\\d?|m?r|sr|d|sp|qa|c[lpd]|mte?\\d?|f|fe|ef|x|ex|note)$");
    static const QRegularExpression tagPattern("<(/?)([a-zA-Z][a-zA-Z0-9]*)([^<>]*)>|<[^>]*$");
    static const QRegularExpression classPattern("\\bclass=[\"']([^\"']*)[\"']");
    static const QRegularExpression numberPattern("\\bdata-number=[\"'](\\d+)");
    static const QStringList blocks{"p", "div", "br", "li", "h1", "h2", "h3", "h4", "h5", "h6"};

    struct Element { QString name; bool hidden; bool red; };
    QList<Element> open;
    QList<VerseBuilder> verses{VerseBuilder(1)};   // the first is for text without number
    bool hasNumbers = false;

    const auto addText = [&](const QString& text) {
        if (open.isEmpty() || !open.last().hidden) {
            QString decoded = decodeEntities(text);
            decoded.remove(QChar(0xB6));   // the KJV's paragraph signs
            verses.last().addText(decoded, !open.isEmpty() && open.last().red);
        }
    };

    qsizetype done = 0;
    QRegularExpressionMatchIterator it = tagPattern.globalMatch(html);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        addText(html.mid(done, match.capturedStart() - done));
        done = match.capturedEnd();

        const QString name = match.captured(2).toLower();
        const QString attributes = match.captured(3);
        if (blocks.contains(name))
            verses.last().addLineBreak();

        if (!match.captured(1).isEmpty()) {
            // Closes the innermost element of that name and any left open in it
            for (qsizetype i = open.count() - 1; i >= 0; --i) {
                if (open[i].name == name) {
                    open.resize(i);
                    break;
                }
            }
            continue;
        }
        if (name.isEmpty() || name == "br" || attributes.endsWith('/'))
            continue;

        Element element{name, false, false};
        if (!open.isEmpty())
            element = {name, open.last().hidden, open.last().red};
        const QStringList classes = classPattern.match(attributes).captured(1).split(' ', Qt::SkipEmptyParts);
        for (const QString& c : classes) {
            if (c == "wj")
                element.red = true;
            else if (leftOut.match(c).hasMatch())
                element.hidden = true;
        }
        const QRegularExpressionMatch number = numberPattern.match(attributes);
        if (classes.contains("v") && number.hasMatch()) {
            verses.append(VerseBuilder(number.captured(1).toInt()));
            hasNumbers = true;
            element.hidden = true;
        }
        open.append(element);
    }
    addText(html.mid(done));

    QList<ApiBibleVerse> result;
    for (qsizetype i = hasNumbers ? 1 : 0; i < verses.count(); ++i) {
        const ApiBibleVerse verse = verses[i].verse();
        if (!verse.text.isEmpty())
            result.append(verse);
    }
    if (hasNumbers || result.isEmpty())
        return result;

    // The service's plain text format: "[1] In the beginning..."
    static const QRegularExpression markerPattern("\\[(\\d+)\\]\\s*");
    const QString text = result.first().text;
    QList<QRegularExpressionMatch> markers;
    QRegularExpressionMatchIterator markerIt = markerPattern.globalMatch(text);
    while (markerIt.hasNext())
        markers.append(markerIt.next());
    if (markers.isEmpty())
        return result;
    result.clear();
    for (qsizetype i = 0; i < markers.count(); ++i) {
        const qsizetype start = markers[i].capturedEnd();
        const qsizetype end = i + 1 < markers.count() ? markers[i + 1].capturedStart() : text.length();
        ApiBibleVerse verse;
        verse.number = markers[i].captured(1).toInt();
        verse.text = text.mid(start, end - start).trimmed();
        if (!verse.text.isEmpty())
            result.append(verse);
    }
    return result;
}

} // namespace

ApiBibleClient::ApiBibleClient(QObject* parent)
    : QObject(parent)
    , m_networkManager(new QNetworkAccessManager(this))
    , m_baseUrl(QStringLiteral("https://rest.api.bible/v1"))
{
}

void ApiBibleClient::setApiKey(const QString& key)
{
    m_apiKey = key.trimmed();
}

QNetworkRequest ApiBibleClient::buildRequest(const QUrl& url) const
{
    QNetworkRequest request(url);
    // API.bible uses a custom 'api-key' header (not Authorization)
    request.setRawHeader("api-key", m_apiKey.toUtf8());
    request.setTransferTimeout(m_timeoutMs);
    return request;
}

void ApiBibleClient::fetchBibles(const QString& languageFilter)
{
    if (!hasApiKey()) {
        emit fetchError(tr("No API.bible key configured. Please set your API key in Settings > Bible."));
        return;
    }

    QUrl url(m_baseUrl + "/bibles");

    QUrlQuery query;
    // Without this, the list lacks the copyright notices
    query.addQueryItem("include-full-details", "true");
    if (!languageFilter.isEmpty()) {
        query.addQueryItem("language", languageFilter);
    }
    url.setQuery(query);

    QNetworkRequest request = buildRequest(url);
    QNetworkReply* reply = m_networkManager->get(request);

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        onBiblesReply(reply);
    });

    qDebug() << "ApiBibleClient: Fetching Bibles list" << (languageFilter.isEmpty() ? "" : "(language: " + languageFilter + ")");
}

void ApiBibleClient::fetchPassage(const QString& bibleId, const QString& passageId)
{
    if (!hasApiKey()) {
        emit fetchError(tr("No API.bible key configured. Please set your API key in Settings > Bible."));
        return;
    }

    if (bibleId.isEmpty() || passageId.isEmpty()) {
        emit fetchError(tr("Bible version and passage reference are required."));
        return;
    }

    // Use content-type=html to preserve red letter (wj) markup
    QUrl url(m_baseUrl + "/bibles/" + bibleId + "/passages/" + passageId);
    QUrlQuery query;
    query.addQueryItem("content-type", "html");
    query.addQueryItem("include-notes", "false");
    query.addQueryItem("include-titles", "false");
    query.addQueryItem("include-chapter-numbers", "false");
    query.addQueryItem("include-verse-numbers", "true");
    query.addQueryItem("include-verse-spans", "false");
    url.setQuery(query);

    get(url, &ApiBibleClient::onPassageReply);

    qDebug() << "ApiBibleClient: Fetching passage:" << passageId << "from Bible:" << bibleId;
}

void ApiBibleClient::searchPassage(const QString& bibleId, const QString& queryText)
{
    if (!hasApiKey()) {
        emit fetchError(tr("No API.bible key configured. Please set your API key in Settings > Bible."));
        return;
    }

    if (bibleId.isEmpty() || queryText.trimmed().isEmpty()) {
        emit fetchError(tr("Bible version and search query are required."));
        return;
    }

    QUrl url(m_baseUrl + "/bibles/" + bibleId + "/search");
    QUrlQuery query;
    query.addQueryItem("query", queryText.trimmed());
    url.setQuery(query);

    get(url, &ApiBibleClient::onSearchReply);

    qDebug() << "ApiBibleClient: Searching:" << queryText << "in Bible:" << bibleId;
}

void ApiBibleClient::get(const QUrl& url, void (ApiBibleClient::*onReply)(QNetworkReply*))
{
    cancel();
    QNetworkReply* reply = m_networkManager->get(buildRequest(url));
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, onReply] {
        m_reply = nullptr;
        (this->*onReply)(reply);
    });
}

void ApiBibleClient::cancel()
{
    if (!m_reply)
        return;
    m_reply->disconnect(this);
    m_reply->abort();
    m_reply->deleteLater();
    m_reply = nullptr;
}

bool ApiBibleClient::readReply(QNetworkReply* reply, QJsonObject& root)
{
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QString errorMsg;

        if (statusCode == 401 || statusCode == 403) {
            errorMsg = tr("API.bible authentication failed. Please check your API key in Settings > Bible.");
        } else if (statusCode == 404) {
            errorMsg = tr("No passage found for the given reference. Please check the reference format.");
        } else if (statusCode == 429) {
            errorMsg = tr("API.bible rate limit exceeded. Please wait before making more requests.");
        } else if (statusCode == 0) {   // no answer at all
            errorMsg = tr("Could not connect to API.bible. Please check your internet connection.");
        } else {
            errorMsg = tr("API.bible error: %1 (HTTP %2)").arg(reply->errorString()).arg(statusCode);
        }

        qWarning() << "ApiBibleClient: Request error:" << reply->errorString() << "HTTP" << statusCode;
        emit fetchError(errorMsg);
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll(), &parseError);
    if (!doc.isObject()) {
        qWarning() << "ApiBibleClient: JSON parse error:" << parseError.errorString();
        emit fetchError(tr("API.bible sent an unexpected answer. If this network asks you to sign in, "
                           "open a web browser and do that first."));
        return false;
    }
    root = doc.object();
    return true;
}

void ApiBibleClient::onBiblesReply(QNetworkReply* reply)
{
    QJsonObject root;
    if (!readReply(reply, root))
        return;
    m_cachedBibles = parseBiblesResponse(root);

    qDebug() << "ApiBibleClient: Loaded" << m_cachedBibles.count() << "Bible versions";
    emit biblesLoaded(m_cachedBibles);
}

void ApiBibleClient::onPassageReply(QNetworkReply* reply)
{
    QJsonObject root;
    if (!readReply(reply, root))
        return;
    ApiBiblePassage passage = parsePassageResponse(root);

    if (passage.isValid()) {
        qDebug() << "ApiBibleClient: Fetched" << passage.verseCount << "verses for" << passage.reference;
        emit passageFetched(passage);
    } else {
        emit fetchError(tr("No passage found for the given reference. Please check the reference format."));
    }
}

void ApiBibleClient::onSearchReply(QNetworkReply* reply)
{
    QJsonObject root;
    if (!readReply(reply, root))
        return;
    ApiBiblePassage passage = parseSearchResponse(root);

    if (passage.isValid()) {
        qDebug() << "ApiBibleClient: Search found" << passage.verseCount << "verses for" << passage.reference;
        emit passageFetched(passage);
    } else {
        emit fetchError(tr("No results found for the search query. Try a scripture reference (e.g., John 3:16)."));
    }
}

QList<ApiBibleVersion> ApiBibleClient::parseBiblesResponse(const QJsonObject& root) const
{
    QList<ApiBibleVersion> bibles;
    QJsonArray dataArray = root["data"].toArray();

    for (const QJsonValue& val : dataArray) {
        QJsonObject bibleObj = val.toObject();

        // Only include text Bibles (skip audio-only)
        if (bibleObj["type"].toString() != "text") {
            continue;
        }

        ApiBibleVersion version;
        version.id = bibleObj["id"].toString();
        version.abbreviation = bibleObj["abbreviation"].toString();
        version.name = bibleObj["name"].toString();
        version.description = bibleObj["descriptionLocal"].toString();
        version.copyright = bibleObj["copyright"].toString();

        QJsonObject langObj = bibleObj["language"].toObject();
        version.language = langObj["name"].toString();
        version.languageId = langObj["id"].toString();

        if (!version.id.isEmpty() && !version.name.isEmpty()) {
            bibles.append(version);
        }
    }

    return bibles;
}

ApiBiblePassage ApiBibleClient::parsePassage(const QJsonObject& passageObj) const
{
    ApiBiblePassage passage;
    passage.reference = passageObj["reference"].toString();
    passage.copyright = passageObj["copyright"].toString();
    passage.verses = parseContent(passageObj["content"].toString());
    passage.verseCount = passage.verses.count();

    QStringList texts;
    for (const ApiBibleVerse& verse : passage.verses)
        texts << verse.text;
    passage.fullText = texts.join(' ');
    return passage;
}

ApiBiblePassage ApiBibleClient::parsePassageResponse(const QJsonObject& root) const
{
    return parsePassage(root["data"].toObject());
}

ApiBiblePassage ApiBibleClient::parseSearchResponse(const QJsonObject& root) const
{
    ApiBiblePassage passage;
    QJsonObject dataObj = root["data"].toObject();

    // Search results can contain "passages" (for reference searches) or "verses" (for keyword searches)
    QJsonArray passagesArray = dataObj["passages"].toArray();
    if (!passagesArray.isEmpty()) {
        // Reference-based: one passage for each reference, e.g. "John 3:16; Romans 5:8"
        QStringList references;
        QStringList texts;
        for (const QJsonValue& value : passagesArray) {
            ApiBiblePassage part = parsePassage(value.toObject());
            if (!part.isValid())
                continue;
            if (passagesArray.size() > 1) {
                // Each verse knows its own reference, as the numbers start again
                QList<int> numbers;
                for (const ApiBibleVerse& verse : part.verses)
                    numbers << verse.number;
                const QStringList verseNames = verseReferences(part.reference, numbers);
                for (int i = 0; i < part.verses.count(); ++i)
                    part.verses[i].reference = verseNames[i];
            }
            references << part.reference;
            texts << part.fullText;
            passage.verses += part.verses;
            if (passage.copyright.isEmpty())   // of the same Bible, so the same for all
                passage.copyright = part.copyright;
        }
        passage.reference = references.join("; ");
        passage.fullText = texts.join(' ');
        passage.verseCount = passage.verses.count();
        return passage;
    }

    // Keyword-based search result
    QJsonArray versesArray = dataObj["verses"].toArray();
    if (!versesArray.isEmpty()) {
        // Combine all verse results
        QStringList references;
        for (const QJsonValue& val : versesArray) {
            QJsonObject verseObj = val.toObject();
            ApiBibleVerse verse;
            // Extract verse number from the ID (e.g., "JHN.3.16" -> 16)
            QString verseId = verseObj["id"].toString();
            QStringList parts = verseId.split('.');
            verse.number = parts.isEmpty() ? 0 : parts.last().toInt();
            QString ref = verseObj["reference"].toString();
            verse.reference = ref;
            const QList<ApiBibleVerse> content = parseContent(verseObj["text"].toString());
            if (!content.isEmpty()) {
                verse.text = content.first().text;
                verse.richText = content.first().richText;
                passage.verses.append(verse);
            }

            if (!ref.isEmpty() && !references.contains(ref)) {
                references.append(ref);
            }
        }

        passage.reference = references.join("; ");
        passage.verseCount = passage.verses.count();

        // Build full text from verses
        QStringList textParts;
        for (const ApiBibleVerse& v : passage.verses) {
            textParts.append(v.text);
        }
        passage.fullText = textParts.join(" ");
    }

    return passage;
}

} // namespace Clarity
