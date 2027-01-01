// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#include "VerseReferences.h"
#include <QRegularExpression>

namespace Clarity {

namespace {

struct Passage {
    QString book;
    int chapter = 0;      ///< First chapter (0: none given, e.g. "Jude 3")
    int lastChapter = 0;
    int lastVerse = 0;    ///< 0: to the end of the last chapter
};

Passage parsePassage(const QString& text, const QString& previousBook)
{
    // "1 John", chapter, ":verse", "-chapter:verse" or "-verse", ", more verses"
    static const QRegularExpression pattern(QStringLiteral(
        "^((?:\\d\\s+)?[^\\d]*?)\\s*(\\d+)(?::(\\d+))?"
        "(?:\\s*[-\\x{2013}\\x{2014}]\\s*(?:(\\d+):)?(\\d+))?(,.*)?$"));
    static const QStringList singleChapterBooks{
        "obadiah", "philemon", "2 john", "3 john", "jude"};

    Passage passage;
    const QRegularExpressionMatch match = pattern.match(text);
    // "3 John" is a book, not chapter 3 of a book without a name
    if (!match.hasMatch()) {
        passage.book = text;
        return passage;
    }
    passage.book = match.captured(1).isEmpty() ? previousBook : match.captured(1);

    const bool hasVerse = !match.captured(3).isEmpty();
    if (!hasVerse && singleChapterBooks.contains(passage.book.toLower()))
        return passage;   // "Jude 3-4": these are the verses

    passage.chapter = passage.lastChapter = match.captured(2).toInt();
    const int end = match.captured(5).toInt();
    if (!match.captured(4).isEmpty())
        passage.lastChapter = match.captured(4).toInt();
    else if (!hasVerse && end > 0)
        passage.lastChapter = end;   // "Psalm 1-2"
    if (hasVerse)
        passage.lastVerse = end > 0 ? end : match.captured(3).toInt();
    return passage;
}

} // namespace

QStringList verseReferences(const QString& passage, const QList<int>& numbers)
{
    QList<Passage> passages;
    for (const QString& part : passage.split(';', Qt::SkipEmptyParts))
        passages << parsePassage(part.trimmed(), passages.isEmpty() ? QString() : passages.last().book);
    if (passages.isEmpty())
        passages << Passage();

    QStringList references;
    int current = 0;
    int chapter = passages[0].chapter;
    int previous = 0;
    for (int number : numbers) {
        const bool startsAgain = number <= previous;
        const bool isLastPassage = current + 1 == passages.count();
        const bool inLastChapter = chapter >= passages[current].lastChapter;
        const bool ended = inLastChapter
            && (startsAgain || (passages[current].lastVerse > 0 && previous >= passages[current].lastVerse));
        if (previous > 0 && ended && !isLastPassage) {
            ++current;
            chapter = passages[current].chapter;
        } else if (startsAgain && chapter > 0) {
            ++chapter;
        }
        previous = number;

        const QString verse = chapter > 0 ? QStringLiteral("%1:%2").arg(chapter).arg(number)
                                          : QString::number(number);
        references << QStringLiteral("%1 %2").arg(passages[current].book, verse).trimmed();
    }
    return references;
}

} // namespace Clarity
