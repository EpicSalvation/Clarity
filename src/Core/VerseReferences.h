// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace Clarity {

/**
 * @brief The reference of each verse of a passage
 * @param passage What the passage is called, e.g. "Matthew 5:48-6:1"
 * @param numbers The numbers of its verses, in order, e.g. 48, 1
 * @return E.g. "Matthew 5:48", "Matthew 6:1"
 *
 * Online services name the passage, but only number its verses. Several
 * passages may be separated by semicolons ("John 3:16; Romans 5:8").
 */
QStringList verseReferences(const QString& passage, const QList<int>& numbers);

} // namespace Clarity
