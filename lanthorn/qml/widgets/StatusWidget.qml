// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "status" widget: network connectivity icon and battery readout (when present).
Row {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "free"
    property string form: ""

    readonly property bool _hasNetwork: greeter !== null && greeter.hasNetwork
    readonly property bool _networkOnline: greeter !== null && greeter.networkOnline
    readonly property bool _hasBattery: greeter !== null && greeter.hasBattery
    readonly property int _battery: greeter ? greeter.batteryPercentage : 0
    readonly property bool _charging: greeter !== null && greeter.batteryCharging
    readonly property bool _low: _hasBattery && !_charging && _battery < 15

    spacing: Metrics.iconGap
    rightPadding: place === "bar" ? Metrics.space8 : 0

    Accessible.role: Accessible.StaticText
    Accessible.name: {
        const parts = [];
        if (_hasNetwork)
            parts.push(_networkOnline ? qsTr("Network on") : qsTr("Network off"));
        if (_hasBattery)
            parts.push(qsTr("battery %1%").arg(_battery));
        return parts.join(", ");
    }

    Icon {
        anchors.verticalCenter: parent.verticalCenter
        visible: root._hasNetwork
        name: root._networkOnline ? "wifi" : "wifiOff"
        color: Theme.muted
    }

    Icon {
        anchors.verticalCenter: parent.verticalCenter
        visible: root._hasBattery
        name: root._charging ? "batteryCharging" : "battery"
        color: root._low ? Theme.danger : Theme.muted
    }

    Text {
        anchors.verticalCenter: parent.verticalCenter
        visible: root._hasBattery
        text: root._battery + "%"
        textFormat: Text.PlainText
        color: root._low ? Theme.danger : Theme.muted
        font.family: Metrics.fontMono
        font.pixelSize: Metrics.textLabel
        font.weight: Metrics.weightBody
    }
}
