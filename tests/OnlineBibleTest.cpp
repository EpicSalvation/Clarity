// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

/**
 * Scripture from the ESV API and API.Bible.
 *
 * A small local web server takes the place of the real services, so no keys
 * or internet connection are needed. The replies have the form described at
 * https://api.esv.org/docs/passage-text/ and https://docs.api.bible. The verses
 * in them are from public domain translations, or made up.
 */

#include "TestSupport.h"

#include "Control/ApiBibleScriptureDialog.h"
#include "Control/ControlWindow.h"
#include "Control/EsvScriptureDialog.h"
#include "Core/ApiBibleClient.h"
#include "Core/ApiBibleScriptureItem.h"
#include "Core/EsvApiClient.h"
#include "Core/EsvScriptureItem.h"
#include "Core/Presentation.h"
#include "Core/PresentationModel.h"
#include "Core/SettingsManager.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTextDocument>
#include <QTimer>
#include <QUrlQuery>

#include <functional>

using namespace Clarity;
using namespace TestSupport;

namespace {

QByteArray json(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

/// Answers every request with the same reply, and remembers the requests
class FakeService
{
public:
    struct Request { QUrl url; QByteArray headers; };

    FakeService()
    {
        server.listen(QHostAddress::LocalHost);
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
            QTcpSocket* socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                QByteArray data = socket->property("data").toByteArray() + socket->readAll();
                socket->setProperty("data", data);
                if (!data.contains("\r\n\r\n"))
                    return;
                socket->setProperty("data", QByteArray());
                requests << Request{QUrl::fromEncoded(data.split(' ').at(1)), data};
                if (silent)
                    return;
                const QByteArray answer = replyTo ? replyTo(requests.last().url) : body;
                const auto send = [this, socket, answer, code = status] {
                    socket->write("HTTP/1.1 " + QByteArray::number(code) + " Status\r\nContent-Length: "
                                  + QByteArray::number(answer.size()) + "\r\nConnection: close\r\n\r\n" + answer);
                    socket->disconnectFromHost();
                };
                QTimer::singleShot(delayMs, socket, send);
            });
        });
    }
    QString url() const { return QString("http://127.0.0.1:%1").arg(server.serverPort()); }

    QTcpServer server;
    int status = 200;
    int delayMs = 0;
    bool silent = false;
    QByteArray body;
    std::function<QByteArray(const QUrl&)> replyTo;
    QList<Request> requests;
};

QByteArray esvReply(const QString& canonical, const QStringList& passages)
{
    return json({{"query", canonical}, {"canonical", canonical},
                 {"passages", QJsonArray::fromStringList(passages)}});
}

QByteArray esvVerses(const QString& canonical, int first, int last)
{
    QString text;
    for (int i = first; i <= last; ++i)
        text += QString("[%1] Verse text %1. ").arg(i);
    return esvReply(canonical, {text + "(ESV)"});
}

QString verseNumber(int number, const QString& sid = "JHN 3")
{
    return QString(R"(<span data-number="%1" data-sid="%2:%1" class="v">%1</span>)").arg(number).arg(sid);
}

QByteArray passagesReply(const QString& reference, const QString& content,
                         const QString& copyright = "PUBLIC DOMAIN")
{
    return json({{"query", reference}, {"data", QJsonObject{{"passages", QJsonArray{
        QJsonObject{{"id", "JHN.3.16"}, {"reference", reference}, {"content", content},
                    {"verseCount", 1}, {"copyright", copyright}}}}}}});
}

/// Two Bibles. As in the real service, copyright is only included on request.
QByteArray biblesReply(const QUrl& url)
{
    const bool details = QUrlQuery(url).queryItemValue("include-full-details") == "true";
    QJsonArray bibles;
    for (const char* name : {"AAA", "BBB"}) {
        QJsonObject bible{{"id", QString("%1-id").arg(name)}, {"abbreviation", name}, {"name", QString("Bible %1").arg(name)},
                          {"type", "text"}, {"language", QJsonObject{{"id", "eng"}, {"name", "English"}}}};
        if (details)
            bible["copyright"] = QString("(C) %1").arg(name);
        bibles << bible;
    }
    return json({{"data", bibles}});
}

/// The passage or error a client delivers
template<class Client, class Passage>
struct Outcome
{
    explicit Outcome(Client& client)
        : fetched(&client, &Client::passageFetched), failed(&client, &Client::fetchError) {}
    bool wait() { return QTest::qWaitFor([this] { return fetched.count() + failed.count() > 0; }, 5000); }
    Passage passage() { return fetched.isEmpty() ? Passage() : fetched.last().first().template value<Passage>(); }
    QString error() { return failed.isEmpty() ? QString() : failed.last().first().toString(); }
    QSignalSpy fetched, failed;
};

EsvPassage fetchEsv(const QByteArray& reply)
{
    FakeService service;
    service.body = reply;
    EsvApiClient client;
    client.setBaseUrl(service.url());
    client.setApiKey("key");
    Outcome<EsvApiClient, EsvPassage> outcome(client);
    client.fetchPassage("John 3:16");
    outcome.wait();
    return outcome.passage();
}

ApiBiblePassage searchApiBible(const QByteArray& reply)
{
    FakeService service;
    service.body = reply;
    ApiBibleClient client;
    client.setBaseUrl(service.url());
    client.setApiKey("key");
    Outcome<ApiBibleClient, ApiBiblePassage> outcome(client);
    client.searchPassage("id", "John 3:16");
    outcome.wait();
    return outcome.passage();
}

ApiBiblePassage apiBibleContent(const QString& content)
{
    return searchApiBible(passagesReply("John 3:16", content));
}

template<class Verse>
QStringList asText(const QList<Verse>& verses)
{
    QStringList lines;
    for (const Verse& verse : verses)
        lines << QString("%1|%2").arg(verse.number).arg(verse.text);
    return lines;
}

/// What is on the reference line of every slide
QStringList referenceLines(const PresentationItem& item)
{
    QStringList lines;
    for (const Slide& slide : item.cachedSlides()) {
        for (const TextZone& zone : slide.textZones()) {
            if (zone.id == "reference")
                lines << zone.text;
        }
    }
    return lines;
}

QString bodyOf(const Slide& slide)
{
    for (const TextZone& zone : slide.textZones()) {
        if (zone.id == "body")
            return zone.text;
    }
    return slide.text();
}

QJsonArray verseArray(const QList<int>& numbers)
{
    QJsonArray verses;
    for (int number : numbers)
        verses << QJsonObject{{"number", number}, {"text", QString("Text %1").arg(number)}};
    return verses;
}

/// The control window, connected to the local server
class Window
{
public:
    Window()
    {
        SettingsManager settings;
        settings.setEsvApiKey("esv-key");
        settings.setApiBibleApiKey("bible-key");
        window = std::make_unique<ControlWindow>();
        window->show();
        esv = window->findChild<EsvApiClient*>();
        esv->setBaseUrl(esvService.url());
        bible = window->findChild<ApiBibleClient*>();
        bible->setBaseUrl(bibleService.url());
        bibleService.replyTo = biblesReply;
        press("newPresentation");
    }
    void press(const char* slot)
    {
        QVERIFY(QMetaObject::invokeMethod(window.get(), slot, Qt::DirectConnection));
    }
    Presentation* presentation() const { return window->findChild<PresentationModel*>()->presentation(); }

    /// Runs a command that opens dialogs, handling each in turn
    void inDialog(const char* slot, const std::function<void(QDialog*)>& react)
    {
        bool opened = false, busy = false;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || busy)
                return;
            busy = opened = true;
            react(dialog);
            if (dialog->isVisible())   // a failed check must not hang the test
                dialog->reject();
            busy = false;
        });
        poll.start(10);
        press(slot);
        QVERIFY(opened);
    }
    void insertEsv(const QByteArray& reply)
    {
        esvService.body = reply;
        inDialog("onInsertScripture", [](QDialog* dialog) {
            auto* page = dialog->findChild<EsvScriptureDialog*>();
            dialog->findChild<QTabWidget*>()->setCurrentWidget(page);
            search(page, "John 3");
            QTRY_VERIFY(page->hasValidContent());
            for (QCheckBox* box : page->findChildren<QCheckBox*>())
                box->setChecked(true);   // one verse per slide, with numbers and references
            dialog->accept();
        });
    }
    static void search(QWidget* page, const QString& text)
    {
        for (QLineEdit* edit : page->findChildren<QLineEdit*>()) {
            if (edit->placeholderText().contains("John 3:16"))
                edit->setText(text);
        }
        QVERIFY(QMetaObject::invokeMethod(page, "onSearch", Qt::DirectConnection));
    }
    /// The number of ESV verses, as shown in the settings
    int countInSettings()
    {
        int count = -1;
        inDialog("onSettings", [&](QDialog* dialog) {
            for (QLabel* label : dialog->findChildren<QLabel*>()) {
                if (label->text().contains("/ 500"))
                    count = label->text().section(' ', 0, 0).toInt();
            }
        });
        return count;
    }

    FakeService esvService, bibleService;
    std::unique_ptr<ControlWindow> window;
    EsvApiClient* esv;
    ApiBibleClient* bible;
};

} // namespace

class OnlineBibleTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        wipeStorage();
        QSettings(QCoreApplication::organizationName(), QCoreApplication::applicationName()).clear();
        SettingsManager settings;
        settings.setHasCompletedMainTour(true);
        settings.setAutoCheckForUpdates(false);
        settings.setRemoteControlEnabled(false);
    }

    // === ESV: requests and replies ===

    void esvRequestCarriesKeyAndReference()
    {
        FakeService service;
        service.body = esvVerses("John 3:16", 16, 16);
        EsvApiClient client;
        client.setBaseUrl(service.url());
        client.setApiKey("  secret  ");
        Outcome<EsvApiClient, EsvPassage> outcome(client);
        client.fetchPassage(" 1 John 3:16; Romans 5:8 & 9 ");
        QVERIFY(outcome.wait());
        QCOMPARE(service.requests.count(), 1);
        QVERIFY(service.requests[0].headers.toLower().contains("authorization: token secret\r\n"));
        const QUrlQuery query(service.requests[0].url);
        QCOMPARE(query.queryItemValue("q", QUrl::FullyDecoded), "1 John 3:16; Romans 5:8 & 9");
        QCOMPARE(query.queryItemValue("include-headings"), "false");
        QCOMPARE(query.queryItemValue("include-footnotes"), "false");
    }

    void esvTextIsSplit_data()
    {
        QTest::addColumn<QStringList>("passages");
        QTest::addColumn<QStringList>("expected");

        QTest::newRow("one") << QStringList{"  [35] Jesus wept. (ESV)"} << QStringList{"35|Jesus wept."};
        QTest::newRow("several") << QStringList{"  [1] First one, [2] second one.\n\n  [3] Third. (ESV)"}
                                 << QStringList{"1|First one,", "2|second one.", "3|Third."};
        QTest::newRow("poetry keeps its lines") << QStringList{"[1] Line one;\n    line two.\n\n[2] Line three. (ESV)"}
                                                << QStringList{"1|Line one;\n    line two.", "2|Line three."};
        QTest::newRow("psalm title is left out") << QStringList{"A Psalm of David.\n\n  [1] The text. (ESV)"}
                                                 << QStringList{"1|The text."};
        QTest::newRow("next chapter") << QStringList{"[48] Last. [1] First. (ESV)"} << QStringList{"48|Last.", "1|First."};
        QTest::newRow("next chapter, with its number") << QStringList{"[48] Last. [6:1] First. (ESV)"}
                                                       << QStringList{"48|Last.", "1|First."};
        QTest::newRow("two passages") << QStringList{"[16] One. (ESV)", "[8] Two. (ESV)"} << QStringList{"16|One.", "8|Two."};
        QTest::newRow("no numbers") << QStringList{"Only text. (ESV)"} << QStringList{"1|Only text."};
        QTest::newRow("other brackets") << QStringList{"[1] Text [with a note] goes on. [2] Next. (ESV)"}
                                        << QStringList{"1|Text [with a note] goes on.", "2|Next."};
    }
    void esvTextIsSplit()
    {
        QFETCH(QStringList, passages);
        QFETCH(QStringList, expected);
        const EsvPassage passage = fetchEsv(esvReply("John 3", passages));
        QCOMPARE(asText(passage.verses), expected);
        QCOMPARE(passage.verseCount, expected.count());
        QVERIFY(passage.copyright.contains("Crossway"));
    }

    void esvUnknownReference()
    {
        QCOMPARE(EsvPassage().verseCount, 0);
        for (const QByteArray& reply : {esvReply("", {}), esvReply("John 99", {})}) {
            FakeService service;
            service.body = reply;
            EsvApiClient client;
            client.setBaseUrl(service.url());
            client.setApiKey("key");
            Outcome<EsvApiClient, EsvPassage> outcome(client);
            client.fetchPassage("John 99");
            QVERIFY(outcome.wait());
            QCOMPARE(outcome.fetched.count(), 0);
            QVERIFY2(outcome.error().contains("No passage found"), qPrintable(outcome.error()));
        }
    }

    // === Errors, the same for both services ===

    void errors_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QString>("expected");
        QTest::newRow("bad key") << 401 << QByteArray("{}") << "check your API key";
        QTest::newRow("forbidden") << 403 << QByteArray("{}") << "check your API key";
        QTest::newRow("too many") << 429 << QByteArray("{}") << "rate limit";
        QTest::newRow("broken server") << 500 << QByteArray("{}") << "HTTP 500";
        // The sign-in page of a guest network, or a proxy. The reference is fine.
        QTest::newRow("web page") << 200 << QByteArray("<html>Please sign in</html>") << "unexpected answer";
        QTest::newRow("cut off") << 200 << QByteArray("{\"canonical\":\"John") << "unexpected answer";
        QTest::newRow("no server") << 0 << QByteArray() << "internet connection";
        QTest::newRow("no answer") << -1 << QByteArray() << "internet connection";
    }
    void errors()
    {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QString, expected);
        FakeService service;
        const QString url = service.url();
        service.status = status;
        service.body = body;
        service.silent = status == -1;
        if (status == 0)
            service.server.close();

        EsvApiClient esv;
        esv.setBaseUrl(url);
        esv.setTimeout(300);
        esv.setApiKey("secret-key");
        QSignalSpy esvErrors(&esv, &EsvApiClient::fetchError);
        esv.fetchPassage("John 3:16");

        ApiBibleClient bible;
        bible.setBaseUrl(url);
        bible.setTimeout(300);
        bible.setApiKey("secret-key");
        QSignalSpy bibleErrors(&bible, &ApiBibleClient::fetchError);
        bible.searchPassage("id", "John 3:16");

        // Refused connections take two seconds on Windows
        QTRY_COMPARE(esvErrors.count(), 1);
        QVERIFY2(esvErrors[0][0].toString().contains(expected), qPrintable(esvErrors[0][0].toString()));
        QTRY_COMPARE(bibleErrors.count(), 1);
        QVERIFY2(bibleErrors[0][0].toString().contains(expected), qPrintable(bibleErrors[0][0].toString()));

        bible.fetchBibles("");
        QTRY_COMPARE(bibleErrors.count(), 2);
        QVERIFY2(bibleErrors[1][0].toString().contains(expected), qPrintable(bibleErrors[1][0].toString()));
    }

    void nothingIsSentWithoutKeyOrReference()
    {
        FakeService service;
        EsvApiClient esv;
        esv.setBaseUrl(service.url());
        ApiBibleClient bible;
        bible.setBaseUrl(service.url());
        QSignalSpy esvErrors(&esv, &EsvApiClient::fetchError);
        QSignalSpy bibleErrors(&bible, &ApiBibleClient::fetchError);
        esv.fetchPassage("John 3:16");
        bible.searchPassage("id", "John 3:16");
        bible.fetchBibles();
        esv.setApiKey("key");
        bible.setApiKey("key");
        esv.fetchPassage("  ");
        bible.searchPassage("id", "  ");
        bible.searchPassage("", "John 3:16");
        QCOMPARE(esvErrors.count(), 2);
        QCOMPARE(bibleErrors.count(), 4);
        QTest::qWait(100);
        QCOMPARE(service.requests.count(), 0);
    }

    void onlyTheLastSearchCounts()
    {
        FakeService service;
        service.replyTo = [&](const QUrl& url) {
            const QString query = QUrlQuery(url).queryItemValue("q", QUrl::FullyDecoded);
            service.delayMs = query.startsWith("Slow") ? 300 : 0;
            return esvVerses(query, 1, 1);
        };
        EsvApiClient client;
        client.setBaseUrl(service.url());
        client.setApiKey("key");
        Outcome<EsvApiClient, EsvPassage> outcome(client);
        client.fetchPassage("Slow 1");
        QTRY_COMPARE(service.requests.count(), 1);
        client.fetchPassage("Fast 1");
        QTest::qWait(600);
        QCOMPARE(outcome.fetched.count(), 1);
        QCOMPARE(outcome.failed.count(), 0);
        QCOMPARE(outcome.passage().canonical, "Fast 1");
    }

    // === API.Bible: replies ===

    void apiBibleRequest()
    {
        FakeService service;
        service.body = passagesReply("John 3:16", verseNumber(16) + "Text");
        ApiBibleClient client;
        client.setBaseUrl(service.url());
        client.setApiKey("secret");
        Outcome<ApiBibleClient, ApiBiblePassage> outcome(client);
        client.searchPassage("abc-02", "1 John 3:16 & 17");
        QVERIFY(outcome.wait());
        QCOMPARE(service.requests[0].url.path(), "/bibles/abc-02/search");
        QVERIFY(service.requests[0].headers.toLower().contains("api-key: secret\r\n"));
        QCOMPARE(QUrlQuery(service.requests[0].url).queryItemValue("query", QUrl::FullyDecoded), "1 John 3:16 & 17");
        QCOMPARE(outcome.passage().copyright, "PUBLIC DOMAIN");
    }

    void bibleList()
    {
        FakeService service;
        service.body = json({{"data", QJsonArray{
            QJsonObject{{"id", "1"}, {"abbreviation", "ASV"}, {"name", "American Standard"}, {"type", "text"},
                        {"descriptionLocal", QJsonValue::Null}, {"copyright", "PD"},
                        {"language", QJsonObject{{"id", "eng"}, {"name", "English"}}}},
            QJsonObject{{"id", "2"}, {"abbreviation", "AUD"}, {"name", "Spoken"}, {"type", "audio"}},
            QJsonObject{{"abbreviation", "BAD"}, {"name", "No ID"}, {"type", "text"}}}}});
        ApiBibleClient client;
        client.setBaseUrl(service.url());
        client.setApiKey("key");
        QSignalSpy loaded(&client, &ApiBibleClient::biblesLoaded);
        client.fetchBibles("");
        QVERIFY(loaded.wait());
        QCOMPARE(client.cachedBibles().count(), 1);
        QCOMPARE(client.cachedBibles()[0].abbreviation, "ASV");
        QCOMPARE(client.cachedBibles()[0].languageId, "eng");
        QCOMPARE(client.cachedBibles()[0].copyright, "PD");
        // Copyright is only in the list if asked for
        QCOMPARE(QUrlQuery(service.requests[0].url).queryItemValue("include-full-details"), "true");
    }

    void apiBibleVerses_data()
    {
        QTest::addColumn<QString>("content");
        QTest::addColumn<QStringList>("expected");
        const QString v1 = verseNumber(1), v2 = verseNumber(2);

        QTest::newRow("paragraphs") << "<p class=\"p\">" + v1 + "One. " + v2 + "Two,</p><p class=\"p\">still two.</p>"
                                    << QStringList{"1|One.", "2|Two,\nstill two."};
        QTest::newRow("class first") << R"(<p><span class="v" data-number="7">7</span>Seven.</p>)" << QStringList{"7|Seven."};
        QTest::newRow("verse range") << R"(<p><span data-number="4-5" data-sid="JHN 3:4-5" class="v">4-5</span>Both.</p>)"
                                     << QStringList{"4|Both."};
        QTest::newRow("headings are left out")
            << "<p class=\"s1\">The Beginning</p><p class=\"p\">" + v1 + "One.</p><p class=\"s\">Next part</p>"
               "<p class=\"r\">(Luke 1)</p><p class=\"p\">" + v2 + "Two.</p>"
            << QStringList{"1|One.", "2|Two."};
        QTest::newRow("notes are left out")
            << "<p>" + v1 + "One<span class=\"f\"><span class=\"ft\">Or: a</span></span> more.</p>" << QStringList{"1|One more."};
        QTest::newRow("paragraph sign") << "<p>" + v1 + QString::fromUtf8("¶ One.</p>") << QStringList{"1|One."};
        QTest::newRow("entities") << "<p>" + v1 + "&#8220;A &amp; B&#x201D; &lt;c&gt;&nbsp;&amp;lt; &rsquo;</p>"
                                  << QStringList{QString::fromUtf8("1|“A & B” <c> &lt; ’")};
        QTest::newRow("text format") << "[1] One. [2] Two." << QStringList{"1|One.", "2|Two."};
        QTest::newRow("begins with a number") << "<p>40 days later.</p>" << QStringList{"1|40 days later."};
        QTest::newRow("damaged") << "<p>" + v1 + "One</b></i> more <span" << QStringList{"1|One more"};
    }
    void apiBibleVerses()
    {
        QFETCH(QString, content);
        QFETCH(QStringList, expected);
        const ApiBiblePassage passage = apiBibleContent(content);
        QCOMPARE(asText(passage.verses), expected);
        QCOMPARE(passage.verseCount, expected.count());
    }

    void redLetters_data()
    {
        QTest::addColumn<QString>("content");
        QTest::addColumn<QStringList>("expected");
        const QString v1 = verseNumber(1), v2 = verseNumber(2);
        const QString red = "<span class=\"jesus\">";

        QTest::newRow("none") << "<p>" + v1 + "One.</p>" << QStringList{""};
        QTest::newRow("part") << "<p>" + v1 + "He said, <span class=\"wj\">Go</span> then.</p>"
                              << QStringList{"He said, " + red + "Go</span> then."};
        QTest::newRow("other markup inside") << "<p>" + v1 + "<span class=\"wj\">The <span class=\"nd\">Lord</span> says</span> so</p>"
                                             << QStringList{red + "The Lord says</span> so"};
        QTest::newRow("other markup before") << "<p>" + v1 + "The <span class=\"nd\">Lord</span>: <span class=\"wj\">Go</span></p>"
                                             << QStringList{"The Lord: " + red + "Go</span>"};
        QTest::newRow("across verses") << "<p>" + v1 + "<span class=\"wj\">One. " + v2 + "Two.</span></p>"
                                       << QStringList{red + "One.</span>", red + "Two.</span>"};
        QTest::newRow("only one verse") << "<p>" + v1 + "<span class=\"wj\">One.</span> " + v2 + "Two.</p>"
                                        << QStringList{red + "One.</span>", ""};
        QTest::newRow("signs stay escaped") << "<p>" + v1 + "<span class=\"wj\">a &lt;b&gt; &amp; c</span></p>"
                                            << QStringList{red + "a &lt;b&gt; &amp; c</span>"};
    }
    void redLetters()
    {
        QFETCH(QString, content);
        QFETCH(QStringList, expected);
        QStringList rich;
        for (const ApiBibleVerse& verse : apiBibleContent(content).verses)
            rich << verse.richText;
        QCOMPARE(rich, expected);
    }

    void redLettersKeepTheLines()
    {
        const auto verses = apiBibleContent("<p class=\"q1\">" + verseNumber(1) + "<span class=\"wj\">Line one,</span></p>"
                                            "<p class=\"q2\"><span class=\"wj\">line two.</span></p>").verses;
        QCOMPARE(verses.count(), 1);
        QTextDocument document;
        document.setHtml(verses[0].richText);
        QCOMPARE(document.toPlainText(), verses[0].text);
        QCOMPARE(verses[0].text, "Line one,\nline two.");
    }

    /// Only the first one was used
    void severalPassages()
    {
        const auto passage = [](const QString& reference, const QString& content, const QString& copyright) {
            return QJsonObject{{"reference", reference}, {"content", content}, {"copyright", copyright}};
        };
        const ApiBiblePassage found = searchApiBible(json({{"data", QJsonObject{{"passages", QJsonArray{
            passage("John 3:16-17", verseNumber(16) + "One." + verseNumber(17) + "Two.", ""),
            passage("John 3:20", verseNumber(20) + "Three.", "(C) AAA"),
            passage("Romans 5", verseNumber(1) + "Four.", "(C) AAA")}}}}}));
        QCOMPARE(asText(found.verses), QStringList({"16|One.", "17|Two.", "20|Three.", "1|Four."}));
        QCOMPARE(found.reference, "John 3:16-17; John 3:20; Romans 5");
        QCOMPARE(found.fullText, "One. Two. Three. Four.");
        QCOMPARE(found.verseCount, 4);
        QCOMPARE(found.copyright, "(C) AAA");

        ApiBibleScriptureItem item(found);
        item.setBibleAbbreviation("ASV");
        item.setIncludeVerseReferences(true);
        QCOMPARE(referenceLines(item), QStringList({"John 3:16 (ASV)", "John 3:17 (ASV)",
                                                    "John 3:20 (ASV)", "Romans 5:1 (ASV)"}));
    }

    void keywordSearch()
    {
        const ApiBiblePassage passage = searchApiBible(json({{"data", QJsonObject{{"verses", QJsonArray{
            QJsonObject{{"id", "JHN.11.35"}, {"reference", "John 11:35"}, {"text", "Jesus wept."}},
            QJsonObject{{"id", "LUK.19.41"}, {"reference", "Luke 19:41"}, {"text", "He wept over it."}}}}}}}));
        QCOMPARE(asText(passage.verses), QStringList({"35|Jesus wept.", "41|He wept over it."}));
        QCOMPARE(passage.reference, "John 11:35; Luke 19:41");

        // Each slide names its own verse, also after saving
        ApiBibleScriptureItem item(passage);
        item.setBibleAbbreviation("ASV");
        item.setIncludeVerseReferences(true);
        const QStringList expected{"John 11:35 (ASV)", "Luke 19:41 (ASV)"};
        QCOMPARE(referenceLines(item), expected);
        std::unique_ptr<ApiBibleScriptureItem> opened(ApiBibleScriptureItem::fromJson(item.toJson()));
        QCOMPARE(referenceLines(*opened), expected);
    }

    // === The reference on each slide ===

    void verseReferences_data()
    {
        QTest::addColumn<QString>("passage");
        QTest::addColumn<QList<int>>("numbers");
        QTest::addColumn<QStringList>("expected");
        const auto row = [](const char* passage, const QList<int>& numbers, const QStringList& expected) {
            QTest::newRow(passage) << QString::fromUtf8(passage) << numbers << expected;
        };
        row("John 3:16", {16}, {"John 3:16"});
        row("John 3:16-17", {16, 17}, {"John 3:16", "John 3:17"});
        row("John 3:16–17", {16, 17}, {"John 3:16", "John 3:17"});
        row("1 John 4:7–8", {7, 8}, {"1 John 4:7", "1 John 4:8"});
        row("Song of Solomon 2:1", {1}, {"Song of Solomon 2:1"});
        row("Psalm 23", {1, 2}, {"Psalm 23:1", "Psalm 23:2"});
        row("Psalm 1–2", {5, 6, 1, 2}, {"Psalm 1:5", "Psalm 1:6", "Psalm 2:1", "Psalm 2:2"});
        row("Matthew 5:48–6:2", {48, 1, 2}, {"Matthew 5:48", "Matthew 6:1", "Matthew 6:2"});
        row("John 3:16, 18", {16, 18}, {"John 3:16", "John 3:18"});
        row("John 3:16; Romans 5:8", {16, 8}, {"John 3:16", "Romans 5:8"});
        row("John 3:16; Romans 5:18–19", {16, 18, 19}, {"John 3:16", "Romans 5:18", "Romans 5:19"});
        row("John 3:16; 4:1", {16, 1}, {"John 3:16", "John 4:1"});
        row("Jude 3–4", {3, 4}, {"Jude 3", "Jude 4"});
        row("Jude 1:3", {3}, {"Jude 1:3"});
        row("Jude", {1, 2}, {"Jude 1", "Jude 2"});
        row("3 John", {1}, {"3 John 1"});
    }
    void verseReferences()
    {
        QFETCH(QString, passage);
        QFETCH(QList<int>, numbers);
        QFETCH(QStringList, expected);
        const QJsonObject common{{"reference", passage}, {"includeVerseReferences", true}, {"verses", verseArray(numbers)}};

        QJsonObject esvJson = common;
        esvJson["type"] = "esvScripture";
        std::unique_ptr<EsvScriptureItem> esv(EsvScriptureItem::fromJson(esvJson));
        QStringList esvExpected = expected;
        QCOMPARE(referenceLines(*esv), esvExpected.replaceInStrings(QRegularExpression("$"), " (ESV)"));

        QJsonObject bibleJson = common;
        bibleJson["type"] = "apiBibleScripture";
        bibleJson["bibleAbbreviation"] = "KJV";
        std::unique_ptr<ApiBibleScriptureItem> bible(ApiBibleScriptureItem::fromJson(bibleJson));
        QStringList bibleExpected = expected;
        QCOMPARE(referenceLines(*bible), bibleExpected.replaceInStrings(QRegularExpression("$"), " (KJV)"));
    }

    /// Versions up to now put "John 3:16-17:16" on the slide, and edits are
    /// found by the text they were made on
    void editsOfOlderFilesSurvive_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<QString>("label");
        QTest::newRow("ESV") << "esvScripture" << "ESV";
        QTest::newRow("API.Bible") << "apiBibleScripture" << "KJV";
    }
    void editsOfOlderFilesSurvive()
    {
        QFETCH(QString, type);
        QFETCH(QString, label);
        const auto open = [](const QJsonObject& saved) -> std::unique_ptr<PresentationItem> {
            if (saved["type"] == "esvScripture")
                return std::unique_ptr<PresentationItem>(EsvScriptureItem::fromJson(saved));
            return std::unique_ptr<PresentationItem>(ApiBibleScriptureItem::fromJson(saved));
        };
        QJsonObject saved{{"type", type}, {"reference", "John 3:16-17"}, {"bibleAbbreviation", "KJV"},
                          {"includeVerseReferences", true}, {"verses", verseArray({16, 17})}};
        Slide edited = open(saved)->cachedSlides()[2];
        auto zones = edited.textZones();
        for (TextZone& zone : zones) {
            if (zone.id == "body")
                zone.text = "Shortened";
        }
        edited.setTextZones(zones);
        edited.setNotes("Slowly");
        auto item = open(saved);
        item->editSlide(2, edited);
        saved = item->toJson();

        QJsonArray edits = saved["slideEdits"].toArray();
        QJsonObject edit = edits[0].toObject();
        edit["sourceHash"] = QString::fromLatin1(QCryptographicHash::hash(
            QString("\nJohn 3:16-17:17 (%1)\n17 Text 17").arg(label).toUtf8(), QCryptographicHash::Sha1).toHex());
        edits[0] = edit;
        saved["slideEdits"] = edits;

        const auto slides = open(saved)->cachedSlides();
        QCOMPARE(bodyOf(slides[2]), "Shortened");
        QCOMPARE(slides[2].notes(), "Slowly");
        QCOMPARE(bodyOf(slides[1]), "16 Text 16");
    }

    // === The dialog ===

    void onlineScriptureIsInserted()
    {
        Window window;
        window.insertEsv(esvVerses("John 3:16–17", 16, 17));
        QCOMPARE(window.presentation()->itemCount(), 2);
        auto* item = qobject_cast<EsvScriptureItem*>(window.presentation()->items().at(1));
        QVERIFY(item);
        QCOMPARE(referenceLines(*item), QStringList({"John 3:16 (ESV)", "John 3:17 (ESV)"}));
    }

    void copyrightIsKept_data()
    {
        QTest::addColumn<QString>("fromPassage");
        QTest::addColumn<QString>("expected");
        QTest::newRow("sent with the passage") << "(C) Passage" << "(C) Passage";
        QTest::newRow("from the list") << "" << "(C) AAA";
    }
    void copyrightIsKept()
    {
        QFETCH(QString, fromPassage);
        QFETCH(QString, expected);
        Window window;
        window.bibleService.replyTo = [&](const QUrl& url) {
            return url.path().endsWith("/search") ? passagesReply("John 3:16", verseNumber(16) + "Text", fromPassage)
                                                  : biblesReply(url);
        };
        window.inDialog("onInsertScripture", [](QDialog* dialog) {
            auto* page = dialog->findChild<ApiBibleScriptureDialog*>();
            dialog->findChild<QTabWidget*>()->setCurrentWidget(page);
            QTRY_COMPARE(page->selectedBibleId(), "AAA-id");
            Window::search(page, "John 3:16");
            QTRY_VERIFY(page->hasValidContent());
            dialog->accept();
        });
        QCOMPARE(window.presentation()->itemCount(), 2);
        auto* item = qobject_cast<ApiBibleScriptureItem*>(window.presentation()->items().at(1));
        QVERIFY(item);
        QCOMPARE(item->copyright(), expected);
    }

    /// The text must not be labelled with a translation chosen while waiting
    void translationOfTheSearchIsNamed()
    {
        Window window;
        window.bibleService.replyTo = [&](const QUrl& url) {
            return url.path().endsWith("/search") ? passagesReply("John 3:16", verseNumber(16) + "Text", "")
                                                  : biblesReply(url);
        };
        window.inDialog("onInsertScripture", [&](QDialog* dialog) {
            auto* page = dialog->findChild<ApiBibleScriptureDialog*>();
            dialog->findChild<QTabWidget*>()->setCurrentWidget(page);
            QTRY_COMPARE(page->selectedBibleId(), "AAA-id");
            window.bibleService.delayMs = 200;
            Window::search(page, "John 3:16");
            for (QComboBox* combo : page->findChildren<QComboBox*>()) {
                if (combo->findData("BBB") >= 0)
                    combo->setCurrentIndex(combo->findData("BBB"));
            }
            QCOMPARE(page->selectedBibleId(), "BBB-id");
            QTRY_VERIFY(page->hasValidContent());
            QCOMPARE(page->passage().bibleAbbreviation, "AAA");
            QCOMPARE(page->passage().copyright, "(C) AAA");
        });
    }

    /// An answer that comes after the dialog was closed isn't for the next one
    void lateAnswerIsDropped()
    {
        Window window;
        window.esvService.delayMs = 300;
        window.esvService.body = esvVerses("John 3:16", 16, 16);
        window.inDialog("onInsertScripture", [](QDialog* dialog) {
            Window::search(dialog->findChild<EsvScriptureDialog*>(), "John 3:16");
            QTest::qWait(100);
        });
        QCOMPARE(window.esvService.requests.count(), 1);
        window.inDialog("onInsertScripture", [](QDialog* dialog) {
            QTest::qWait(600);
            QVERIFY(!dialog->findChild<EsvScriptureDialog*>()->hasValidContent());
        });
    }

    void removedKeyIsNoLongerUsed()
    {
        Window window;
        SettingsManager* settings = window.window->findChild<SettingsManager*>();
        QVERIFY(settings);
        settings->setEsvApiKey("");
        settings->setApiBibleApiKey("");
        window.inDialog("onInsertScripture", [](QDialog*) {});
        QVERIFY(!window.esv->hasApiKey());
        QVERIFY(!window.bible->hasApiKey());
    }

    // === The ESV limit of 500 verses ===

    void versesAreCounted()
    {
        Window window;
        QCOMPARE(window.countInSettings(), 0);
        window.insertEsv(esvVerses("John 3:1–10", 1, 10));
        window.insertEsv(esvVerses("John 4:1–5", 1, 5));
        QCOMPARE(window.countInSettings(), 15);

        window.press("onUndo");
        QCOMPARE(window.countInSettings(), 10);
        window.press("onRedo");
        QCOMPARE(window.countInSettings(), 15);

        window.window->findChild<PresentationModel*>()->removeItem(1);
        QCOMPARE(window.countInSettings(), 5);
    }

    void countStartsAgainWithANewPresentation()
    {
        {
            Window window;
            window.insertEsv(esvVerses("John 3:1–10", 1, 10));
            QCOMPARE(window.countInSettings(), 10);
        }
        Window next;
        QCOMPARE(next.countInSettings(), 0);
    }

    void limitIsPointedOut()
    {
        Window window;
        window.insertEsv(esvVerses("Psalm 119", 1, 176));
        window.insertEsv(esvVerses("Psalm 119", 1, 176));
        const auto statusFor = [&](int verses) {
            window.esvService.body = esvVerses("Psalm 119", 1, verses);
            QString text;
            window.inDialog("onInsertScripture", [&](QDialog* dialog) {
                auto* page = dialog->findChild<EsvScriptureDialog*>();
                Window::search(page, "Psalm 119");
                QTRY_VERIFY(page->hasValidContent());
                for (QLabel* label : page->findChildren<QLabel*>())
                    text += label->text() + '\n';
            });
            return text;
        };
        QVERIFY(!statusFor(148).contains("EXCEEDS"));
        const QString over = statusFor(149);
        QVERIFY2(over.contains("EXCEEDS") && over.contains("352"), qPrintable(over));
    }

    void purgingRemovesEveryCopyOfTheText()
    {
        Window window;
        window.insertEsv(esvVerses("John 3:16–17", 16, 17));
        PresentationItem* item = window.presentation()->items().at(1);
        Slide edited = item->cachedSlides()[1];
        auto zones = edited.textZones();
        for (TextZone& zone : zones) {
            if (zone.id == "body")
                zone.text = "Verse text, a little shorter";
        }
        edited.setTextZones(zones);
        item->editSlide(1, edited);

        window.inDialog("onPurgeEsvCache", [](QDialog* dialog) {
            auto* box = qobject_cast<QMessageBox*>(dialog);
            QVERIFY(box && box->button(QMessageBox::Yes));
            // It can be undone
            QVERIFY(!box->text().contains("cannot be undone"));
            box->button(QMessageBox::Yes)->click();
        });
        QVERIFY(!json(window.presentation()->items().at(1)->toJson()).contains("Verse text"));
        QCOMPARE(window.countInSettings(), 0);
        QCOMPARE(window.presentation()->items().at(1)->cachedSlides().count(), 1);

        window.press("onUndo");
        QCOMPARE(bodyOf(window.presentation()->items().at(1)->cachedSlides()[1]), "Verse text, a little shorter");
        QCOMPARE(window.countInSettings(), 2);
    }
};

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    isolateStorage();
    OnlineBibleTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "OnlineBibleTest.moc"
