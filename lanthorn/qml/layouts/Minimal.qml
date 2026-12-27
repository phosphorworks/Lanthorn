// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "minimal" layout: clock and bare account prompt anchored at bottom-left over
// the contrast-washed wallpaper, with a short floating bar at bottom-right.
Item {
    id: layout

    property GreeterAppController greeter: null
    property real barWidth: 0

    readonly property string edge: "bottom"
    readonly property rect bar: Qt.rect(Math.max(Metrics.screenInset, width - Metrics.screenInset - barWidth), Math.max(0, height - Metrics.screenInset - Metrics.barHeight), barWidth, Metrics.barHeight)
    readonly property bool fused: false
    readonly property bool bare: true
    readonly property list<string> start: []
    readonly property list<string> middle: []
    readonly property list<string> end: ["keyboard", "access", "session", "power"]
    readonly property var _clockObj: clockSlot.item
    readonly property var _userObj: userSlot.item
    readonly property Item clock: _clockObj ? _clockObj.timeItem : null

    function takeFocus(): void {
        if (_userObj && _userObj.takeFocus)
            _userObj.takeFocus();
    }

    Column {
        x: Metrics.space48
        y: Math.max(Metrics.space48, layout.height - height - Metrics.space48)
        spacing: Metrics.gapSection

        GreeterSlot {
            id: clockSlot

            widget: "clock"
            form: "left"
            greeter: layout.greeter
        }

        GreeterSlot {
            id: userSlot

            widget: "user"
            form: "plain"
            greeter: layout.greeter
        }
    }
}
