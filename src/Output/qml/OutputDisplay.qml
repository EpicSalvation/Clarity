// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Troy Dontigney

import QtQuick
import QtQuick.Window

/**
 * Output display window - thin Window wrapper around OutputDisplayContent
 *
 * All visual rendering is in OutputDisplayContent.qml (Item-rooted),
 * shared between this fullscreen window mode and NDI offscreen mode.
 * This wrapper only provides the window itself; C++ places and shows it.
 */
Window {
    id: root

    title: "Clarity - Output Display"
    visible: false
    color: "black"

    // The shared visual content (Item-rooted, same scene used by NDI mode)
    OutputDisplayContent {
        id: content
        anchors.fill: parent
    }

    // Which screen the window is on, and whether it is shown or fullscreen, is
    // controlled from C++ (DisplayWindow), because QML can't tell when a
    // projector is unplugged.

    Component.onCompleted: {
        console.log("OutputDisplay Window wrapper loaded")
    }
}
