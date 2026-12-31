// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

#pragma once

#include "PictureJson.h"
#include <QObject>
#include <QJsonObject>
#include <QString>
#include <QList>

namespace Clarity {

/// A state of the presentation, with its pictures shared (see PictureJson)
struct PresentationSnapshot {
    QJsonObject json;
    SharedPictures pictures;   ///< Freed when no state and no slide has them any more
};

/**
 * @brief Snapshot-based undo/redo manager for presentation edits
 *
 * Stores a snapshot of the whole presentation before each mutation. Its text is
 * small, and pictures are shared, so that is simpler than recording changes.
 * Max 50 undo levels; oldest entries are trimmed on overflow.
 */
class UndoManager : public QObject {
    Q_OBJECT

public:
    explicit UndoManager(QObject* parent = nullptr);

    /**
     * @brief Save a snapshot before a mutation
     * @param snapshot The current presentation state (Presentation::snapshot())
     * @param description Human-readable description (e.g., "Edit Slide")
     *
     * Clears the redo stack (new action invalidates redo history).
     */
    void pushSnapshot(const PresentationSnapshot& snapshot, const QString& description);

    /**
     * @brief Undo the last action
     * @param currentState The current presentation state to push onto redo stack
     * @return The previous state to restore, or an empty one if nothing to undo
     */
    PresentationSnapshot undo(const PresentationSnapshot& currentState);

    /**
     * @brief Redo the last undone action
     * @param currentState The current presentation state to push onto undo stack
     * @return The next state to restore, or an empty one if nothing to redo
     */
    PresentationSnapshot redo(const PresentationSnapshot& currentState);

    /** @brief Clear both undo and redo stacks (e.g., on new/open) */
    void clear();

    bool canUndo() const;
    bool canRedo() const;

    /** @brief Description of the action that would be undone */
    QString undoDescription() const;

    /** @brief Description of the action that would be redone */
    QString redoDescription() const;

signals:
    /** @brief Emitted when canUndo/canRedo state changes */
    void undoRedoStateChanged();

private:
    struct Step {
        PresentationSnapshot state;
        QString description;
    };

    static constexpr int MaxUndoLevels = 50;

    QList<Step> m_undoStack;
    QList<Step> m_redoStack;
};

} // namespace Clarity
