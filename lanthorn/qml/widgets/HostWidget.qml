// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "host" widget: suite mark and machine hostname.
Row {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "free"
    property string form: ""

    spacing: Metrics.iconGap
    leftPadding: place === "bar" ? Metrics.space10 : 0

    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("Computer %1").arg(greeter ? greeter.host : "")

    Icon {
        anchors.verticalCenter: parent.verticalCenter
        name: "phosphor"
        size: Metrics.iconLarge
        color: Theme.logo
    }

    Text {
        anchors.verticalCenter: parent.verticalCenter
        text: root.greeter ? root.greeter.host : ""
        textFormat: Text.PlainText
        color: Theme.text
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightStrong
    }
}
