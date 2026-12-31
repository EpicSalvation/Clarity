// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "BibleImporter.h"
#include <algorithm>
#include <QFile>
#include <QSet>
#include <QFileInfo>
#include <QXmlStreamReader>
#include <QRegularExpression>
#include <QTextStream>
#include <QDebug>

namespace Clarity {

// =============================================================================
// Book Name Mapping Tables
// =============================================================================

// OSIS book IDs to canonical names
static const QMap<QString, QString> OSIS_BOOK_IDS = {
    // Old Testament
    {"gen", "Genesis"}, {"exod", "Exodus"}, {"lev", "Leviticus"},
    {"num", "Numbers"}, {"deut", "Deuteronomy"}, {"josh", "Joshua"},
    {"judg", "Judges"}, {"ruth", "Ruth"}, {"1sam", "1 Samuel"},
    {"2sam", "2 Samuel"}, {"1kgs", "1 Kings"}, {"2kgs", "2 Kings"},
    {"1chr", "1 Chronicles"}, {"2chr", "2 Chronicles"}, {"ezra", "Ezra"},
    {"neh", "Nehemiah"}, {"esth", "Esther"}, {"job", "Job"},
    {"ps", "Psalms"}, {"prov", "Proverbs"}, {"eccl", "Ecclesiastes"},
    {"song", "Song of Solomon"}, {"isa", "Isaiah"}, {"jer", "Jeremiah"},
    {"lam", "Lamentations"}, {"ezek", "Ezekiel"}, {"dan", "Daniel"},
    {"hos", "Hosea"}, {"joel", "Joel"}, {"amos", "Amos"},
    {"obad", "Obadiah"}, {"jonah", "Jonah"}, {"mic", "Micah"},
    {"nah", "Nahum"}, {"hab", "Habakkuk"}, {"zeph", "Zephaniah"},
    {"hag", "Haggai"}, {"zech", "Zechariah"}, {"mal", "Malachi"},
    // New Testament
    {"matt", "Matthew"}, {"mark", "Mark"}, {"luke", "Luke"},
    {"john", "John"}, {"acts", "Acts"}, {"rom", "Romans"},
    {"1cor", "1 Corinthians"}, {"2cor", "2 Corinthians"}, {"gal", "Galatians"},
    {"eph", "Ephesians"}, {"phil", "Philippians"}, {"col", "Colossians"},
    {"1thess", "1 Thessalonians"}, {"2thess", "2 Thessalonians"},
    {"1tim", "1 Timothy"}, {"2tim", "2 Timothy"}, {"titus", "Titus"},
    {"phlm", "Philemon"}, {"heb", "Hebrews"}, {"jas", "James"},
    {"1pet", "1 Peter"}, {"2pet", "2 Peter"}, {"1john", "1 John"},
    {"2john", "2 John"}, {"3john", "3 John"}, {"jude", "Jude"},
    {"rev", "Revelation"}
};

// USFM book IDs (3-letter codes) to canonical names
static const QMap<QString, QString> USFM_BOOK_IDS = {
    // Old Testament
    {"gen", "Genesis"}, {"exo", "Exodus"}, {"lev", "Leviticus"},
    {"num", "Numbers"}, {"deu", "Deuteronomy"}, {"jos", "Joshua"},
    {"jdg", "Judges"}, {"rut", "Ruth"}, {"1sa", "1 Samuel"},
    {"2sa", "2 Samuel"}, {"1ki", "1 Kings"}, {"2ki", "2 Kings"},
    {"1ch", "1 Chronicles"}, {"2ch", "2 Chronicles"}, {"ezr", "Ezra"},
    {"neh", "Nehemiah"}, {"est", "Esther"}, {"job", "Job"},
    {"psa", "Psalms"}, {"pro", "Proverbs"}, {"ecc", "Ecclesiastes"},
    {"sng", "Song of Solomon"}, {"isa", "Isaiah"}, {"jer", "Jeremiah"},
    {"lam", "Lamentations"}, {"ezk", "Ezekiel"}, {"dan", "Daniel"},
    {"hos", "Hosea"}, {"jol", "Joel"}, {"amo", "Amos"},
    {"oba", "Obadiah"}, {"jon", "Jonah"}, {"mic", "Micah"},
    {"nam", "Nahum"}, {"hab", "Habakkuk"}, {"zep", "Zephaniah"},
    {"hag", "Haggai"}, {"zec", "Zechariah"}, {"mal", "Malachi"},
    // New Testament
    {"mat", "Matthew"}, {"mrk", "Mark"}, {"luk", "Luke"},
    {"jhn", "John"}, {"act", "Acts"}, {"rom", "Romans"},
    {"1co", "1 Corinthians"}, {"2co", "2 Corinthians"}, {"gal", "Galatians"},
    {"eph", "Ephesians"}, {"php", "Philippians"}, {"col", "Colossians"},
    {"1th", "1 Thessalonians"}, {"2th", "2 Thessalonians"},
    {"1ti", "1 Timothy"}, {"2ti", "2 Timothy"}, {"tit", "Titus"},
    {"phm", "Philemon"}, {"heb", "Hebrews"}, {"jas", "James"},
    {"1pe", "1 Peter"}, {"2pe", "2 Peter"}, {"1jn", "1 John"},
    {"2jn", "2 John"}, {"3jn", "3 John"}, {"jud", "Jude"},
    {"rev", "Revelation"}
};

// Zefania numeric book IDs (1-66) to canonical names
static const QStringList ZEFANIA_BOOK_ORDER = {
    "Genesis", "Exodus", "Leviticus", "Numbers", "Deuteronomy",
    "Joshua", "Judges", "Ruth", "1 Samuel", "2 Samuel",
    "1 Kings", "2 Kings", "1 Chronicles", "2 Chronicles",
    "Ezra", "Nehemiah", "Esther", "Job", "Psalms", "Proverbs",
    "Ecclesiastes", "Song of Solomon", "Isaiah", "Jeremiah", "Lamentations",
    "Ezekiel", "Daniel", "Hosea", "Joel", "Amos",
    "Obadiah", "Jonah", "Micah", "Nahum", "Habakkuk",
    "Zephaniah", "Haggai", "Zechariah", "Malachi",
    "Matthew", "Mark", "Luke", "John", "Acts",
    "Romans", "1 Corinthians", "2 Corinthians", "Galatians", "Ephesians",
    "Philippians", "Colossians", "1 Thessalonians", "2 Thessalonians",
    "1 Timothy", "2 Timothy", "Titus", "Philemon", "Hebrews",
    "James", "1 Peter", "2 Peter", "1 John", "2 John", "3 John",
    "Jude", "Revelation"
};

// =============================================================================
// BibleImporter Base Class
// =============================================================================

BibleImporter::BibleImporter(QObject* parent)
    : QObject(parent)
{
}

BibleImporter::~BibleImporter()
{
}

QString BibleImporter::normalizeBookName(const QString& name)
{
    QString lower = name.trimmed().toLower();

    // Remove periods (common in OSIS IDs like "Gen.")
    lower.remove('.');

    // Try OSIS IDs first
    if (OSIS_BOOK_IDS.contains(lower)) {
        return OSIS_BOOK_IDS[lower];
    }

    // Try USFM IDs
    if (USFM_BOOK_IDS.contains(lower)) {
        return USFM_BOOK_IDS[lower];
    }

    // Try direct match with canonical names (case-insensitive)
    for (const QString& canonical : ZEFANIA_BOOK_ORDER) {
        if (canonical.toLower() == lower) {
            return canonical;
        }
    }

    // Handle some common variations
    static const QMap<QString, QString> COMMON_VARIATIONS = {
        {"genesis", "Genesis"}, {"psalms", "Psalms"}, {"psalm", "Psalms"},
        {"song of songs", "Song of Solomon"}, {"canticles", "Song of Solomon"},
        {"revelation", "Revelation"}, {"revelations", "Revelation"},
        {"1 samuel", "1 Samuel"}, {"2 samuel", "2 Samuel"},
        {"1 kings", "1 Kings"}, {"2 kings", "2 Kings"},
        {"1 chronicles", "1 Chronicles"}, {"2 chronicles", "2 Chronicles"},
        {"1 corinthians", "1 Corinthians"}, {"2 corinthians", "2 Corinthians"},
        {"1 thessalonians", "1 Thessalonians"}, {"2 thessalonians", "2 Thessalonians"},
        {"1 timothy", "1 Timothy"}, {"2 timothy", "2 Timothy"},
        {"1 peter", "1 Peter"}, {"2 peter", "2 Peter"},
        {"1 john", "1 John"}, {"2 john", "2 John"}, {"3 john", "3 John"}
    };

    if (COMMON_VARIATIONS.contains(lower)) {
        return COMMON_VARIATIONS[lower];
    }

    qWarning() << "BibleImporter: Unknown book name/ID:" << name;
    return QString();
}

QString BibleImporter::stripFormatting(const QString& text)
{
    QString result = text;

    // Remove XML/HTML tags
    static QRegularExpression tagPattern("<[^>]+>");
    result.remove(tagPattern);

    // Decode common HTML entities
    result.replace("&lt;", "<");
    result.replace("&gt;", ">");
    result.replace("&amp;", "&");
    result.replace("&quot;", "\"");
    result.replace("&apos;", "'");
    result.replace("&#39;", "'");

    return result;
}

QString BibleImporter::normalizeWhitespace(const QString& text)
{
    QString result = text;

    // Replace all whitespace sequences with single space
    static QRegularExpression whitespacePattern("\\s+");
    result.replace(whitespacePattern, " ");

    return result.trimmed();
}

// =============================================================================
// Shared by the formats
// =============================================================================

static const int ESTIMATED_TOTAL = 31102; // Typical verse count

/// Whether a USFM style (also used by USX and USFX) is for text that is printed
/// between the verses but isn't part of them: headings, introductions, ...
static bool isHeadingStyle(QString style)
{
    static const QRegularExpression level("\\d+$");
    style.remove(level);
    static const QSet<QString> HEADINGS = {
        "h", "toc", "toca", "mt", "mte", "ms", "mr", "s", "sr", "r", "d", "sp", "qa", "cl", "cp", "cd",
        "rem", "ide", "sts", "usfm", "lit", "imt", "imte", "is", "ip", "ipi", "im", "imi", "ipq", "imq",
        "ipr", "iq", "ili", "iot", "io", "iex", "ie"
    };
    return HEADINGS.contains(style);
}

namespace {

/**
 * Collects the text of a verse while an XML file is read.
 *
 * Verses, paragraphs and the words of Jesus overlap freely in Bible files: a
 * verse can span paragraphs, and a speech can span verses. So this only follows
 * what is open at the moment, instead of expecting one inside the other.
 */
class VerseCollector
{
public:
    explicit VerseCollector(ImportResult& result) : m_result(result) {}

    QString book;
    int chapter = 0;

    void startVerse(int number)
    {
        finishVerse();
        m_verse = number;
        m_mutedDepth = 0;   // e.g. a psalm title that is counted as verse 1
    }

    /// Adds the verse to the result. Does nothing if there is none.
    void finishVerse()
    {
        closeSpan();
        const QString text = m_text.simplified();
        if (m_verse > 0 && chapter > 0 && !book.isEmpty() && !text.isEmpty()) {
            ImportedVerse verse;
            verse.book = book;
            verse.chapter = chapter;
            verse.verse = m_verse;
            verse.text = text;
            // Only store richText if it contains red letter markup
            if (m_hasRed)
                verse.richText = m_richText.simplified();
            m_result.verses.append(verse);
        }
        m_verse = 0;
        m_text.clear();
        m_richText.clear();
        m_hasRed = false;
    }

    // To be called for every element that isn't skipped
    void enterElement() { ++m_depth; }
    void leaveElement()
    {
        if (m_depth == m_redDepth) {
            m_redDepth = 0;
            closeSpan();
        }
        if (m_depth == m_mutedDepth)
            m_mutedDepth = 0;
        --m_depth;
    }

    /// The words of Jesus, until the current element ends
    void redUntilElementEnds() { if (!m_redDepth) m_redDepth = m_depth; }
    /// The words of Jesus, marked with separate elements for start and end
    void setRed(bool red)
    {
        m_red = red;
        if (!red) closeSpan();
    }
    /// Not part of the verse, until the current element ends
    void muteUntilElementEnds() { if (!m_mutedDepth) m_mutedDepth = m_depth; }

    void addText(const QString& text)
    {
        if (m_verse <= 0 || m_mutedDepth) return;
        if ((m_red || m_redDepth) && !m_spanOpen && !text.trimmed().isEmpty()) {
            m_richText += "<span class=\"jesus\">";
            m_spanOpen = true;
            m_hasRed = true;
        }
        m_text += text;
        m_richText += text.toHtmlEscaped();
    }
    /// Between paragraphs and lines there needn't be any whitespace in the file
    void addLineBreak() { addText(" "); }

private:
    void closeSpan()
    {
        if (m_spanOpen) m_richText += "</span>";
        m_spanOpen = false;
    }

    ImportResult& m_result;
    int m_verse = 0;
    QString m_text;
    QString m_richText;
    bool m_hasRed = false;
    bool m_spanOpen = false;
    bool m_red = false;
    int m_depth = 0;
    int m_redDepth = 0;     ///< Depth of the element it ends with, 0 for none
    int m_mutedDepth = 0;
};

} // namespace

// =============================================================================
// OSIS Importer
// =============================================================================

OsisImporter::OsisImporter(QObject* parent)
    : BibleImporter(parent)
{
}

bool OsisImporter::canHandle(const QString& filePath) const
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    // Read first 2KB to check for OSIS signature
    QByteArray header = file.read(2048);
    file.close();

    return header.contains("<osis") || header.contains("<OSIS");
}

ImportResult OsisImporter::import(const QString& filePath)
{
    ImportResult result;
    result.success = false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = tr("Failed to open file: %1").arg(file.errorString());
        return result;
    }

    QXmlStreamReader xml(&file);
    VerseCollector verses(result);
    bool inWork = false;
    bool verseIsContainer = false;   // <verse>text</verse>, not <verse sID/>text<verse eID/>
    QString redQuote;                // ID of an open <q who="Jesus" sID/>

    while (!xml.atEnd()) {
        xml.readNext();

        if (xml.isStartElement()) {
            const QString elementName = xml.name().toString().toLower();
            const QXmlStreamAttributes attributes = xml.attributes();

            // Extract translation metadata from the header
            if (elementName == "osistext") {
                result.translation.code = attributes.value("osisIDWork").toString().toUpper();
            } else if (inWork && (elementName == "title" || elementName == "language" || elementName == "rights")) {
                const QString value = xml.readElementText(QXmlStreamReader::IncludeChildElements);
                QString& target = elementName == "title" ? result.translation.name
                                : elementName == "language" ? result.translation.language
                                : result.translation.copyright;
                // The first work is the Bible itself
                if (target.isEmpty())
                    target = value;
                continue;
            }
            // Printed with the text, but not Scripture
            if (elementName == "note" || elementName == "title" || elementName == "figure") {
                xml.skipCurrentElement();
                continue;
            }

            verses.enterElement();
            const QString sID = attributes.value("sID").toString();
            const QString eID = attributes.value("eID").toString();
            if (elementName == "work") {
                inWork = true;
            } else if (elementName == "verse") {
                verses.finishVerse();
                verseIsContainer = eID.isEmpty() && sID.isEmpty();
                if (!eID.isEmpty())
                    continue;

                // "Gen.1.1", also "Bible:Gen.1.1". Merged verses are
                // "Gen.1.1-Gen.1.2" or "Gen.1.1 Gen.1.2": take the first.
                static const QRegularExpression separator("[-\\s]");
                const QString osisID = attributes.value("osisID").toString();
                const QStringList parts = (osisID.isEmpty() ? sID : osisID).trimmed()
                    .section(separator, 0, 0).section(':', -1).split('.');
                if (parts.size() < 3)
                    continue;
                verses.book = normalizeBookName(parts[0]);
                verses.chapter = parts[1].toInt();
                verses.startVerse(parts[2].toInt());
                if (!result.verses.isEmpty() && result.verses.size() % 500 == 0)
                    emit progressChanged(result.verses.size(), ESTIMATED_TOTAL, tr("Parsing %1...").arg(verses.book));
            } else if (elementName == "q") {
                // <q who="Jesus"> is for the words of Jesus
                if (!eID.isEmpty()) {
                    if (eID == redQuote) {
                        verses.setRed(false);
                        redQuote.clear();
                    }
                } else if (attributes.value("who").compare(QLatin1String("jesus"), Qt::CaseInsensitive) == 0) {
                    if (sID.isEmpty()) {
                        verses.redUntilElementEnds();
                    } else {
                        verses.setRed(true);
                        redQuote = sID;
                    }
                }
            } else if (elementName == "p" || elementName == "l" || elementName == "lb" || elementName == "lg"
                       || elementName == "div") {
                verses.addLineBreak();
            }
        } else if (xml.isEndElement()) {
            const QString elementName = xml.name().toString().toLower();
            if (elementName == "work")
                inWork = false;
            else if (elementName == "verse" && verseIsContainer)
                verses.finishVerse();
            verses.leaveElement();
        } else if (xml.isCharacters()) {
            verses.addText(stripFormatting(xml.text().toString()));
        }
    }
    verses.finishVerse();

    if (xml.hasError()) {
        result.error = tr("XML parsing error: %1 at line %2")
            .arg(xml.errorString())
            .arg(xml.lineNumber());
        return result;
    }

    // Set default translation info if not found
    if (result.translation.code.isEmpty()) {
        QFileInfo fi(filePath);
        result.translation.code = fi.baseName().toUpper().left(10);
    }
    if (result.translation.name.isEmpty()) {
        result.translation.name = result.translation.code;
    }

    if (result.verses.isEmpty()) {
        result.error = tr("No verses found in file");
        return result;
    }

    result.success = true;
    qDebug() << "OsisImporter: Imported" << result.verses.size() << "verses";
    return result;
}

// =============================================================================
// USFM Importer
// =============================================================================

UsfmImporter::UsfmImporter(QObject* parent)
    : BibleImporter(parent)
{
}

bool UsfmImporter::canHandle(const QString& filePath) const
{
    QFileInfo fi(filePath);
    QString ext = fi.suffix().toLower();

    // Check extension
    if (ext == "usfm" || ext == "sfm") {
        return true;
    }

    // Check content for USFM markers
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QByteArray header = file.read(4096);
    file.close();

    // Look for USFM markers
    return header.contains("\\id ") || header.contains("\\c ") || header.contains("\\v ");
}

/// Removes what is written into the text of a USFM verse but isn't part of it
static QString removeUsfmExtras(const QString& text)
{
    QString result = text;

    // Footnotes, cross-references, pictures, alternative numbers: \f ... \f*
    static const QRegularExpression notes(R"(\\(f|fe|ef|x|ex|fig|rq|va|vp|ca)\s.*?\\\1\*)",
        QRegularExpression::DotMatchesEverythingOption);
    result.remove(notes);

    // Milestones: \qt-s |who="Pilate"\*
    static const QRegularExpression milestones(R"(\\[a-z]+\d*-[se]\b[^\\]*\\\*)");
    result.remove(milestones);

    // Attributes of a word: \w loved|lemma="agapao" strong="G25"\w*
    static const QRegularExpression attributes(R"(\|[^\\|]*(?=\\\+?[a-z]+\d*\*))");
    result.remove(attributes);

    return result;
}

/// Removes the markers themselves, like \add, \+nd and \nd*
static QString removeUsfmMarkers(QString text)
{
    // The space after an opening marker belongs to the marker
    static const QRegularExpression markers(R"(\\\+?[a-z]+\d*(\*|\s)?)");
    return text.remove(markers);
}

QString UsfmImporter::stripUsfmMarkers(const QString& text)
{
    return removeUsfmMarkers(removeUsfmExtras(text));
}

/**
 * @brief Convert USFM text to HTML preserving red letter markup
 *
 * Converts \wj ...\wj* markers to <span class="jesus">...</span>
 * while stripping other USFM markers.
 */
static QString usfmToRichText(const QString& text)
{
    QString result = removeUsfmExtras(text).toHtmlEscaped();

    // \wj is the "words of Jesus" marker in USFM
    static const QRegularExpression wjPattern(R"(\\\+?wj\s+(.*?)\\\+?wj\*)",
        QRegularExpression::DotMatchesEverythingOption);
    result.replace(wjPattern, "<span class=\"jesus\">\\1</span>");

    return removeUsfmMarkers(result);
}

ImportResult UsfmImporter::import(const QString& filePath)
{
    ImportResult result;
    result.success = false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = tr("Failed to open file: %1").arg(file.errorString());
        return result;
    }

    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);

    QString content = in.readAll();
    file.close();

    QString currentBook;
    int currentChapter = 0;
    int currentVerseNum = 0;
    QString currentVerseText;
    int verseCount = 0;
    int estimatedTotal = 31102;

    // Helper lambda to save the current verse
    auto saveCurrentVerse = [&]() {
        if (currentVerseNum > 0 && !currentBook.isEmpty() && currentChapter > 0) {
            QString text = stripUsfmMarkers(currentVerseText);
            text = normalizeWhitespace(text);
            if (!text.isEmpty()) {
                ImportedVerse iv;
                iv.book = currentBook;
                iv.chapter = currentChapter;
                iv.verse = currentVerseNum;
                iv.text = text;

                // Check for red letter markup (\wj markers)
                if (currentVerseText.contains("\\wj")) {
                    QString richText = usfmToRichText(currentVerseText);
                    richText = normalizeWhitespace(richText);
                    if (richText.contains("class=\"jesus\"")) {
                        iv.richText = richText;
                    }
                }

                result.verses.append(iv);
                verseCount++;

                if (verseCount % 500 == 0) {
                    emit progressChanged(verseCount, estimatedTotal,
                        tr("Parsing %1 %2...").arg(currentBook).arg(currentChapter));
                }
            }
        }
        currentVerseNum = 0;
        currentVerseText.clear();
    };

    // Process line by line for robustness
    QStringList lines = content.split('\n');
    bool inHeading = false;

    for (const QString& line : lines) {
        QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }

        // Check for \id marker (book identifier)
        if (trimmed.startsWith("\\id ")) {
            saveCurrentVerse();
            // Extract book code (first word after \id)
            QString rest = trimmed.mid(4).trimmed();
            QString bookCode = rest.split(QRegularExpression("\\s+")).first();
            currentBook = normalizeBookName(bookCode);
            currentChapter = 0;
            qDebug() << "USFM: Found book" << bookCode << "->" << currentBook;
            continue;
        }

        // Check for \c marker (chapter)
        static QRegularExpression chapterPattern("^\\\\c\\s+(\\d+)");
        QRegularExpressionMatch chapterMatch = chapterPattern.match(trimmed);
        if (chapterMatch.hasMatch()) {
            saveCurrentVerse();
            currentChapter = chapterMatch.captured(1).toInt();
            continue;
        }

        // Check for \v marker (verse) - can appear at start or within line
        static QRegularExpression versePattern("\\\\v\\s+(\\d+[-\\d]*)\\s*");
        QRegularExpressionMatchIterator verseMatches = versePattern.globalMatch(trimmed);

        // Headings and the like can come in the middle of a verse. They go on
        // until the next marker.
        static const QRegularExpression lineMarker(R"(^\\([a-z]+\d*)(?![a-z\d*]))");
        if (trimmed.startsWith('\\')) {
            const QRegularExpressionMatch marker = lineMarker.match(trimmed);
            inHeading = marker.hasMatch() && isHeadingStyle(marker.captured(1));
        }

        if (verseMatches.hasNext()) {
            inHeading = false;
            // Line contains verse marker(s)
            int lastPos = 0;

            while (verseMatches.hasNext()) {
                QRegularExpressionMatch vm = verseMatches.next();

                // Text before this verse marker belongs to previous verse
                if (lastPos < vm.capturedStart()) {
                    QString textBefore = trimmed.mid(lastPos, vm.capturedStart() - lastPos);
                    if (currentVerseNum > 0) {
                        currentVerseText += " " + textBefore;
                    }
                }

                // Save previous verse and start new one
                saveCurrentVerse();

                // Parse verse number (handle ranges like "1-2" by taking first number)
                QString verseNumStr = vm.captured(1);
                if (verseNumStr.contains('-')) {
                    verseNumStr = verseNumStr.split('-').first();
                }
                currentVerseNum = verseNumStr.toInt();
                lastPos = vm.capturedEnd();
            }

            // Text after the last verse marker
            if (lastPos < trimmed.length()) {
                currentVerseText = trimmed.mid(lastPos);
            }
        } else if (currentVerseNum > 0 && !inHeading) {
            // No verse marker - continuation of current verse
            currentVerseText += " " + trimmed;
        }
    }

    // Save final verse
    saveCurrentVerse();

    // Set default translation info if not found in file
    if (result.translation.code.isEmpty()) {
        QFileInfo fi(filePath);
        result.translation.code = fi.baseName().toUpper().left(10);
    }
    if (result.translation.name.isEmpty()) {
        result.translation.name = result.translation.code;
    }

    if (result.verses.isEmpty()) {
        result.error = tr("No verses found in file. Ensure the file contains \\id, \\c, and \\v markers.");
        return result;
    }

    result.success = true;
    result.warnings.append(tr("USFM files typically contain one book. Import all book files for complete Bible."));
    qDebug() << "UsfmImporter: Imported" << result.verses.size() << "verses from" << currentBook;
    return result;
}

// =============================================================================
// USX Importer
// =============================================================================

UsxImporter::UsxImporter(QObject* parent)
    : BibleImporter(parent)
{
}

bool UsxImporter::canHandle(const QString& filePath) const
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QByteArray header = file.read(2048);
    file.close();

    return header.contains("<usx") || header.contains("<USX");
}

ImportResult UsxImporter::import(const QString& filePath)
{
    ImportResult result;
    result.success = false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = tr("Failed to open file: %1").arg(file.errorString());
        return result;
    }

    QXmlStreamReader xml(&file);
    VerseCollector verses(result);

    while (!xml.atEnd()) {
        xml.readNext();

        if (xml.isStartElement()) {
            const QString elementName = xml.name().toString().toLower();
            const QXmlStreamAttributes attributes = xml.attributes();
            const QString style = attributes.value("style").toString().toLower();
            const QString number = attributes.value("number").toString();

            // Printed with the text, but not Scripture
            if (elementName == "note" || elementName == "figure") {
                xml.skipCurrentElement();
                continue;
            }
            verses.enterElement();

            if (elementName == "book") {
                verses.finishVerse();
                verses.book = normalizeBookName(attributes.value("code").toString());
                verses.chapter = 0;
            } else if (elementName == "chapter") {
                // Without a number it is the end of the chapter
                verses.finishVerse();
                if (!number.isEmpty())
                    verses.chapter = number.toInt();
            } else if (elementName == "verse") {
                // Without a number it is the end of the verse. Older files don't
                // have that. "1-2" are merged verses: take the first.
                verses.finishVerse();
                if (!number.isEmpty())
                    verses.startVerse(number.section('-', 0, 0).toInt());
                if (!result.verses.isEmpty() && result.verses.size() % 500 == 0)
                    emit progressChanged(result.verses.size(), ESTIMATED_TOTAL, tr("Parsing %1...").arg(verses.book));
            } else if (elementName == "para" || elementName == "cell") {
                verses.addLineBreak();
                if (isHeadingStyle(style))
                    verses.muteUntilElementEnds();
            } else if (elementName == "char" && style == "wj") {
                verses.redUntilElementEnds();   // "words of Jesus"
            }
        } else if (xml.isEndElement()) {
            verses.leaveElement();
        } else if (xml.isCharacters()) {
            verses.addText(xml.text().toString());
        }
    }
    verses.finishVerse();

    if (xml.hasError()) {
        result.error = tr("XML parsing error: %1").arg(xml.errorString());
        return result;
    }

    if (result.translation.code.isEmpty()) {
        QFileInfo fi(filePath);
        result.translation.code = fi.baseName().toUpper().left(10);
    }
    if (result.translation.name.isEmpty()) {
        result.translation.name = result.translation.code;
    }

    if (result.verses.isEmpty()) {
        result.error = tr("No verses found in file");
        return result;
    }

    result.success = true;
    qDebug() << "UsxImporter: Imported" << result.verses.size() << "verses";
    return result;
}

// =============================================================================
// USFX Importer
// =============================================================================

UsfxImporter::UsfxImporter(QObject* parent)
    : BibleImporter(parent)
{
}

bool UsfxImporter::canHandle(const QString& filePath) const
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QByteArray header = file.read(2048);
    file.close();

    return header.contains("<usfx") || header.contains("<USFX");
}

ImportResult UsfxImporter::import(const QString& filePath)
{
    ImportResult result;
    result.success = false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = tr("Failed to open file: %1").arg(file.errorString());
        return result;
    }

    QXmlStreamReader xml(&file);
    VerseCollector verses(result);

    while (!xml.atEnd()) {
        xml.readNext();

        if (xml.isStartElement()) {
            const QString elementName = xml.name().toString().toLower();
            const QXmlStreamAttributes attributes = xml.attributes();
            const QString id = attributes.value("id").toString();

            // Footnotes, cross-references and pictures
            if (elementName == "f" || elementName == "fe" || elementName == "x" || elementName == "fig") {
                xml.skipCurrentElement();
                continue;
            }
            verses.enterElement();

            if (elementName == "book") {
                verses.finishVerse();
                verses.book = normalizeBookName(id);
                verses.chapter = 0;
            } else if (elementName == "c") {
                verses.finishVerse();
                verses.chapter = id.toInt();
            } else if (elementName == "v") {
                // "1-2" are merged verses: take the first
                verses.startVerse(id.section('-', 0, 0).toInt());
                if (!result.verses.isEmpty() && result.verses.size() % 500 == 0)
                    emit progressChanged(result.verses.size(), ESTIMATED_TOTAL, tr("Parsing %1...").arg(verses.book));
            } else if (elementName == "ve") {
                verses.finishVerse();
            } else if (elementName == "wj") {
                verses.redUntilElementEnds();   // "words of Jesus"
            } else if (isHeadingStyle(elementName)
                       || (elementName == "p" && isHeadingStyle(attributes.value("sfm").toString().toLower()))) {
                verses.addLineBreak();
                verses.muteUntilElementEnds();
            } else if (elementName == "p" || elementName == "q" || elementName == "b" || elementName == "tc") {
                verses.addLineBreak();
            }
        } else if (xml.isEndElement()) {
            verses.leaveElement();
        } else if (xml.isCharacters()) {
            verses.addText(stripFormatting(xml.text().toString()));
        }
    }
    verses.finishVerse();

    if (xml.hasError()) {
        result.error = tr("XML parsing error: %1").arg(xml.errorString());
        return result;
    }

    if (result.translation.code.isEmpty()) {
        QFileInfo fi(filePath);
        result.translation.code = fi.baseName().toUpper().left(10);
    }
    if (result.translation.name.isEmpty()) {
        result.translation.name = result.translation.code;
    }

    if (result.verses.isEmpty()) {
        result.error = tr("No verses found in file");
        return result;
    }

    result.success = true;
    qDebug() << "UsfxImporter: Imported" << result.verses.size() << "verses";
    return result;
}

// =============================================================================
// Zefania Importer
// =============================================================================

ZefaniaImporter::ZefaniaImporter(QObject* parent)
    : BibleImporter(parent)
{
}

bool ZefaniaImporter::canHandle(const QString& filePath) const
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QByteArray header = file.read(2048);
    file.close();

    // Zefania uses <XMLBIBLE> or <xmlbible> root element
    return header.contains("<XMLBIBLE") || header.contains("<xmlbible") ||
           header.contains("<BIBLEBOOK") || header.contains("<biblebook");
}

QString ZefaniaImporter::bookFromNumber(int number)
{
    if (number >= 1 && number <= ZEFANIA_BOOK_ORDER.size()) {
        return ZEFANIA_BOOK_ORDER[number - 1];
    }
    return QString();
}

/// The text of a <VERS> element. Notes are left out, formatting is ignored.
static QString readZefaniaVerse(QXmlStreamReader& xml)
{
    QString text;
    for (int depth = 1; depth > 0 && !xml.atEnd();) {
        xml.readNext();
        if (xml.isStartElement()) {
            const QString elementName = xml.name().toString().toLower();
            if (elementName == "note" || elementName == "xref" || elementName == "remark") {
                xml.skipCurrentElement();
                continue;
            }
            if (elementName == "br")
                text += ' ';
            ++depth;
        } else if (xml.isEndElement()) {
            --depth;
        } else if (xml.isCharacters()) {
            text += xml.text();
        }
    }
    return text;
}

ImportResult ZefaniaImporter::import(const QString& filePath)
{
    ImportResult result;
    result.success = false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = tr("Failed to open file: %1").arg(file.errorString());
        return result;
    }

    QXmlStreamReader xml(&file);

    QString currentBook;
    int currentChapter = 0;
    int verseCount = 0;
    int estimatedTotal = 31102;

    while (!xml.atEnd() && !xml.hasError()) {
        QXmlStreamReader::TokenType token = xml.readNext();

        if (token == QXmlStreamReader::StartElement) {
            QString elementName = xml.name().toString().toLower();

            // Translation info from INFORMATION element
            if (elementName == "title" && result.translation.name.isEmpty()) {
                result.translation.name = xml.readElementText();
            } else if (elementName == "identifier" && result.translation.code.isEmpty()) {
                result.translation.code = xml.readElementText().toUpper();
            } else if (elementName == "language") {
                result.translation.language = xml.readElementText();
            } else if (elementName == "rights" || elementName == "copyright") {
                result.translation.copyright = xml.readElementText();
            }

            // Book element: <BIBLEBOOK bnumber="1"> or <BIBLEBOOK bname="Genesis">
            if (elementName == "biblebook") {
                QString bnum = xml.attributes().value("bnumber").toString();
                QString bname = xml.attributes().value("bname").toString();

                if (!bnum.isEmpty()) {
                    currentBook = bookFromNumber(bnum.toInt());
                } else if (!bname.isEmpty()) {
                    currentBook = normalizeBookName(bname);
                }
            }

            // Chapter element: <CHAPTER cnumber="1">
            if (elementName == "chapter") {
                QString cnum = xml.attributes().value("cnumber").toString();
                if (!cnum.isEmpty()) {
                    currentChapter = cnum.toInt();
                }
            }

            // Verse element: <VERS vnumber="1">verse text</VERS>
            if (elementName == "vers") {
                QString vnum = xml.attributes().value("vnumber").toString();
                if (!vnum.isEmpty() && !currentBook.isEmpty() && currentChapter > 0) {
                    int verseNum = vnum.toInt();
                    QString verseText = readZefaniaVerse(xml);

                    verseText = stripFormatting(verseText);
                    verseText = normalizeWhitespace(verseText);

                    if (!verseText.isEmpty() && verseNum > 0) {
                        ImportedVerse iv;
                        iv.book = currentBook;
                        iv.chapter = currentChapter;
                        iv.verse = verseNum;
                        iv.text = verseText;
                        result.verses.append(iv);
                        verseCount++;

                        if (verseCount % 500 == 0) {
                            emit progressChanged(verseCount, estimatedTotal,
                                tr("Parsing %1...").arg(currentBook));
                        }
                    }
                }
            }
        }
    }

    if (xml.hasError()) {
        result.error = tr("XML parsing error: %1").arg(xml.errorString());
        return result;
    }

    if (result.translation.code.isEmpty()) {
        QFileInfo fi(filePath);
        result.translation.code = fi.baseName().toUpper().left(10);
    }
    if (result.translation.name.isEmpty()) {
        result.translation.name = result.translation.code;
    }

    if (result.verses.isEmpty()) {
        result.error = tr("No verses found in file");
        return result;
    }

    result.success = true;
    qDebug() << "ZefaniaImporter: Imported" << result.verses.size() << "verses";
    return result;
}

// =============================================================================
// TSV Importer
// =============================================================================

TsvImporter::TsvImporter(QObject* parent)
    : BibleImporter(parent)
{
}

bool TsvImporter::canHandle(const QString& filePath) const
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    // Read first line to check for TSV header
    QByteArray firstLine = file.readLine();
    file.close();

    // Check for expected TSV header columns
    return firstLine.contains("orig_book_index") &&
           firstLine.contains("orig_chapter") &&
           firstLine.contains("text");
}

QString TsvImporter::bookFromIndex(const QString& index)
{
    // Format: "01O" = book 1 Old Testament, "40N" = book 40 (Matthew) New Testament
    // Extract the numeric part
    QString numPart = index;
    numPart.remove(QRegularExpression("[ON]$")); // Remove O or N suffix

    int bookNum = numPart.toInt();
    if (bookNum < 1 || bookNum > ZEFANIA_BOOK_ORDER.size()) {
        return QString();
    }

    return ZEFANIA_BOOK_ORDER[bookNum - 1];
}

ImportResult TsvImporter::import(const QString& filePath)
{
    ImportResult result;
    result.success = false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        result.error = tr("Failed to open file: %1").arg(file.errorString());
        return result;
    }

    QTextStream in(&file);
    in.setEncoding(QStringConverter::Utf8);

    // Read and parse header line
    QString headerLine = in.readLine();
    QStringList headers = headerLine.split('\t');

    // Find column indices
    int bookCol = headers.indexOf("orig_book_index");
    int chapterCol = headers.indexOf("orig_chapter");
    int verseCol = headers.indexOf("orig_verse");
    int textCol = headers.indexOf("text");

    if (bookCol < 0 || chapterCol < 0 || verseCol < 0 || textCol < 0) {
        result.error = tr("TSV file missing required columns (orig_book_index, orig_chapter, orig_verse, text)");
        return result;
    }

    int verseCount = 0;
    int estimatedTotal = 31102;
    int lineNum = 1;
    const int lastCol = std::max({bookCol, chapterCol, verseCol, textCol});
    QString lastBook;

    while (!in.atEnd()) {
        QString line = in.readLine();
        lineNum++;

        QStringList fields = line.split('\t');
        if (fields.size() <= lastCol) {
            continue; // Skip malformed lines
        }

        QString bookIndex = fields[bookCol].trimmed();
        int chapter = fields[chapterCol].toInt();
        int verse = fields[verseCol].toInt();
        QString text = fields[textCol].trimmed();

        // Convert book index to canonical name
        QString bookName = bookFromIndex(bookIndex);
        if (bookName.isEmpty()) {
            // Try treating it as a direct book number
            int bookNum = bookIndex.toInt();
            if (bookNum >= 1 && bookNum <= ZEFANIA_BOOK_ORDER.size()) {
                bookName = ZEFANIA_BOOK_ORDER[bookNum - 1];
            }
        }

        if (bookName.isEmpty() || chapter < 1 || verse < 1 || text.isEmpty()) {
            continue; // Skip invalid rows
        }

        ImportedVerse iv;
        iv.book = bookName;
        iv.chapter = chapter;
        iv.verse = verse;
        iv.text = text;
        result.verses.append(iv);
        verseCount++;

        // Emit progress every 500 verses
        if (verseCount % 500 == 0) {
            emit progressChanged(verseCount, estimatedTotal,
                tr("Parsing %1...").arg(bookName));
        }

        lastBook = bookName;
    }

    file.close();

    // Set translation info from filename
    QFileInfo fi(filePath);
    result.translation.code = fi.baseName().toUpper().left(10);
    result.translation.name = result.translation.code;

    if (result.verses.isEmpty()) {
        result.error = tr("No verses found in TSV file");
        return result;
    }

    result.success = true;
    qDebug() << "TsvImporter: Imported" << result.verses.size() << "verses";
    return result;
}

// =============================================================================
// Importer Factory
// =============================================================================

std::unique_ptr<BibleImporter> BibleImporterFactory::createForFile(const QString& filePath, QObject* parent)
{
    // Try each importer in order of specificity

    // TSV format (check first - simple header detection)
    auto tsv = std::make_unique<TsvImporter>(parent);
    if (tsv->canHandle(filePath)) {
        return tsv;
    }

    // XML formats
    auto osis = std::make_unique<OsisImporter>(parent);
    if (osis->canHandle(filePath)) {
        return osis;
    }

    auto zefania = std::make_unique<ZefaniaImporter>(parent);
    if (zefania->canHandle(filePath)) {
        return zefania;
    }

    auto usx = std::make_unique<UsxImporter>(parent);
    if (usx->canHandle(filePath)) {
        return usx;
    }

    auto usfx = std::make_unique<UsfxImporter>(parent);
    if (usfx->canHandle(filePath)) {
        return usfx;
    }

    // USFM (text-based, check last as it's more permissive)
    auto usfm = std::make_unique<UsfmImporter>(parent);
    if (usfm->canHandle(filePath)) {
        return usfm;
    }

    return nullptr;
}

QString BibleImporterFactory::detectFormat(const QString& filePath)
{
    auto importer = createForFile(filePath);
    if (importer) {
        return importer->formatName();
    }
    return QString();
}

QString BibleImporterFactory::fileFilter()
{
    return QObject::tr("Bible Files (*.xml *.osis *.usfm *.sfm *.tsv *.csv *.txt);;"
                       "OSIS XML (*.xml *.osis);;"
                       "USFM (*.usfm *.sfm);;"
                       "Zefania XML (*.xml);;"
                       "TSV/CSV (*.tsv *.csv *.txt);;"
                       "All Files (*)");
}

} // namespace Clarity
