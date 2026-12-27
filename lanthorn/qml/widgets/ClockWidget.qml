// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "clock" widget: compact time in the bar, display time and date in free slots.
Item {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "free"
    property string form: ""

    readonly property bool _bar: place === "bar"
    readonly property Item timeItem: time
    readonly property string _timeText: greeter ? Qt.formatTime(greeter.now, "HH:mm") : ""
    readonly property string _dateText: greeter ? greeter.now.toLocaleDateString(Qt.locale(), "dddd, d MMMM") : ""

    implicitWidth: _bar ? small.implicitWidth + 2 * Metrics.space10 : lines.implicitWidth
    implicitHeight: _bar ? small.implicitHeight : lines.implicitHeight

    Accessible.role: Accessible.StaticText
    Accessible.name: _timeText + ", " + _dateText

    Text {
        id: small

        anchors.horizontalCenter: parent.horizontalCenter
        visible: root._bar
        text: root._timeText
        textFormat: Text.PlainText
        color: Theme.text
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightStrong
        font.features: {
            "tnum": 1
        }
    }

    Column {
        id: lines

        visible: !root._bar
        spacing: Metrics.space8

        Text {
            id: time

            anchors.horizontalCenter: root.form === "left" ? undefined : parent.horizontalCenter
            text: root._timeText
            textFormat: Text.PlainText
            color: Theme.text
            opacity: root.greeter && root.greeter.stage === "session" && !Motion.reduced && root.greeter.animated ? 0 : 1
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textDisplay
            font.weight: Metrics.weightBody
            font.features: {
                "tnum": 1
            }
        }

        Text {
            anchors.horizontalCenter: root.form === "left" ? undefined : parent.horizontalCenter
            text: root._dateText
            textFormat: Text.PlainText
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textHeading
            font.weight: Metrics.weightBody
        }
    }
}
