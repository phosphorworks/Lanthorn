// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// Default "centered" layout: fused top bar, display clock above the account
// surface, and compact clock relocation to the bar on short outputs.
Item {
    id: layout

    property GreeterAppController greeter: null
    property real barWidth: 0

    readonly property real _room: height - bar.y - bar.height - card.height - 2 * Metrics.gapLoose
    readonly property bool compact: _room < clockSlot.implicitHeight + Metrics.space32

    readonly property string edge: "top"
    readonly property rect bar: Qt.rect(Metrics.screenInset, Metrics.screenInset - Metrics.space2, Math.max(0, width - 2 * Metrics.screenInset), Metrics.barHeight)
    readonly property bool fused: true
    readonly property bool bare: false
    readonly property bool _narrow: width < 600
    readonly property list<string> start: !compact ? ["host"] : _narrow ? ["clock"] : ["host", "clock"]
    readonly property list<string> middle: []
    readonly property list<string> end: _narrow ? ["keyboard", "access", "session", "power"] : ["status", "keyboard", "access", "session", "power"]
    readonly property var _clockObj: clockSlot.item
    readonly property var _userObj: userSlot.item
    readonly property Item clock: !compact && _clockObj ? _clockObj.timeItem : null

    function takeFocus(): void {
        if (_userObj && _userObj.takeFocus)
            _userObj.takeFocus();
    }

    Column {
        readonly property real _below: layout.bar.y + layout.bar.height

        anchors.horizontalCenter: parent.horizontalCenter
        y: _below + Math.max(Metrics.gapLoose, (layout.height - _below - height) / 2)
        spacing: Metrics.space32

        GreeterSlot {
            id: clockSlot

            anchors.horizontalCenter: parent.horizontalCenter
            visible: !layout.compact
            widget: "clock"
            greeter: layout.greeter
        }

        Surface {
            id: card

            property bool shaderAnchor: true

            anchors.horizontalCenter: parent.horizontalCenter
            padding: Metrics.padCard
            height: implicitHeight
            clip: true

            Behavior on height {
                enabled: layout.greeter !== null && layout.greeter.animated && !Motion.reduced

                FlowSpring {}
            }

            GreeterSlot {
                id: userSlot

                widget: "user"
                form: "card"
                greeter: layout.greeter
            }
        }
    }
}
