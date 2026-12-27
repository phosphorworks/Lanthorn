// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "session" widget: shows the active session name in the bar and opens the
// desktop session list in the ShellBody drawer.
BarChip {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "bar"
    property string form: ""

    readonly property var _sessions: greeter ? greeter.sessions : []
    readonly property int _currentIndex: greeter ? greeter.currentSessionIndex : 0

    text: qsTr("Session")
    icons: ["screen"]
    label: _sessions.length > 0 && _currentIndex >= 0 && _currentIndex < _sessions.length ? (_sessions[_currentIndex].name ?? "") : ""
    focusPolicy: Qt.TabFocus
    active: greeter !== null && greeter.openPanel === "session"
    Accessible.role: Accessible.Button
    Accessible.name: label !== "" ? qsTr("Session: %1").arg(label) : text

    onClicked: if (greeter)
        greeter.togglePanel("session")

    Component.onCompleted: if (panelHost)
        panelHost.attachPanel("session", root, panel)
    Component.onDestruction: if (panelHost)
        panelHost.detachPanel("session", root)

    Component {
        id: panel

        Column {
            width: 240
            padding: Metrics.space8

            Repeater {
                model: root._sessions

                ListRow {
                    required property int index
                    required property var modelData

                    width: parent.width - 2 * Metrics.space8
                    icon: modelData.supportsHandoff === true ? "phosphor" : "screen"
                    text: modelData.name ?? ""
                    value: modelData.kind === "x11" ? qsTr("X11") : ""
                    selected: index === root._currentIndex
                    onClicked: {
                        if (root.greeter) {
                            root.greeter.selectSessionByIndex(index);
                            root.greeter.closePanel();
                        }
                    }
                }
            }
        }
    }
}
