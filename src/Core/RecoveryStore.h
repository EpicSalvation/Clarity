// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QLockFile>
#include <QString>
#include <memory>

namespace Clarity {

/// Unsaved work left behind by a Clarity that crashed or was killed.
struct RecoveredPresentation {
    QString recoveryFile;      ///< Where this copy lives
    QString originalPath;      ///< The .cly it was opened from (empty if never saved)
    QDateTime savedAt;         ///< When the copy was made
    QJsonObject presentation;  ///< Same format as a .cly file
};

/**
 * @brief Keeps a copy of unsaved work on disk so a crash can't lose it
 *
 * WHY THIS EXISTS: a presentation was only written to disk when the user
 * pressed Save, so a crash or power cut lost everything since then.
 *
 * HOW IT WORKS: while there are unsaved changes, the control window
 * periodically calls save(); once they are saved or deliberately discarded it
 * calls clear(). A recovery file that still exists after its program has gone
 * is therefore, by definition, work somebody lost.
 *
 * The copy is separate from the user's .cly: autosaving over the real file
 * would commit edits they may be about to discard.
 *
 * TELLING "CRASHED" FROM "STILL RUNNING": nothing stops someone from opening
 * Clarity twice, and the second window must not offer the first one's open work
 * as lost. So each program holds a lock file ("<id>.lock") beside its recovery
 * file ("<id>.json"). QLockFile records the owner's process ID and treats the
 * lock as free once that process is gone, even after a crash or reboot.
 */
class RecoveryStore {
public:
    explicit RecoveryStore(const QString& directory);

    /**
     * @brief Write (or replace) this program's recovery copy
     * @param originalPath The .cly being edited, or empty if never saved
     */
    bool save(const QJsonObject& presentation, const QString& originalPath);

    /// Remove this program's recovery copy: there is no unsaved work any more
    void clear();

    /// Work left behind by programs that are no longer running, newest first
    QList<RecoveredPresentation> findAbandoned() const;

    /// Delete one abandoned copy, once restored elsewhere or refused by the user
    static bool discard(const RecoveredPresentation& recovered);

private:
    QString m_directory;
    QString m_basePath;                 ///< This program's files, minus suffix
    std::unique_ptr<QLockFile> m_lock;  ///< Held while our recovery file exists
};

} // namespace Clarity
