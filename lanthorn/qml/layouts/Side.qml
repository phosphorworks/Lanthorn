// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "side" layout: left vertical surface holding the clock, account list, prompt,
// and host badge; floating short bar at bottom-right.
Item {
    id: layout

    property GreeterAppController greeter: null
    property real barWidth: 0

    readonly property string edge: "bottom"
    readonly property rect bar: Qt.rect(Math.max(Metrics.screenInset, width - Metrics.screenInset - barWidth), Math.max(0, height - Metrics.screenInset - Metrics.barHeight), barWidth, Metrics.barHeight)
    readonly property bool fused: false
    readonly property bool bare: false
    readonly property list<string> start: []
    readonly property list<string> middle: []
    readonly property list<string> end: ["status", "keyboard", "access", "session", "power"]
    readonly property var _clockObj: clockSlot.item
    readonly property var _userObj: userSlot.item
    readonly property Item clock: _clockObj ? _clockObj.timeItem : null

    function takeFocus(): void {
        if (_userObj && _userObj.takeFocus)
            _userObj.takeFocus();
    }

    Surface {
        id: panel

        property bool shaderAnchor: true

        x: Metrics.screenInset
        y: Metrics.screenInset
        width: Math.min(380, layout.width * 0.46)
        height: Math.max(0, layout.height - 2 * Metrics.screenInset)
        padding: Metrics.pageMargin

        GreeterSlot {
            id: clockSlot

            widget: "clock"
            form: "left"
            greeter: layout.greeter
        }

        GreeterSlot {
            id: userSlot

            anchors.verticalCenter: parent.verticalCenter
            anchors.verticalCenterOffset: clockSlot.height / 2
            width: parent.width
            stretch: true
            widget: "user"
            form: "list"
            greeter: layout.greeter
        }

        GreeterSlot {
            anchors.bottom: parent.bottom
            widget: "host"
            greeter: layout.greeter
        }
    }
}
