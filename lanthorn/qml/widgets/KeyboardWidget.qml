// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "keyboard" widget: always shows the active keyboard layout code in the bar
// and opens the layout switcher list in the ShellBody drawer.
BarChip {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "bar"
    property string form: ""

    readonly property var _keyboards: greeter ? greeter.keyboards : []
    readonly property int _currentIndex: greeter ? greeter.currentKeyboardIndex : 0

    text: qsTr("Keyboard layout")
    icons: ["keyboard"]
    label: _keyboards.length > 0 && _currentIndex >= 0 && _currentIndex < _keyboards.length ? (_keyboards[_currentIndex].code ?? "") : ""
    focusPolicy: Qt.TabFocus
    active: greeter !== null && greeter.openPanel === "keyboard"
    Accessible.role: Accessible.Button
    Accessible.name: label !== "" ? qsTr("Keyboard layout: %1").arg(label) : text

    onClicked: if (greeter)
        greeter.togglePanel("keyboard")

    Component.onCompleted: if (panelHost)
        panelHost.attachPanel("keyboard", root, panel)
    Component.onDestruction: if (panelHost)
        panelHost.detachPanel("keyboard", root)

    Component {
        id: panel

        Column {
            width: 240
            padding: Metrics.space8

            Repeater {
                model: root._keyboards

                ListRow {
                    required property int index
                    required property var modelData

                    width: parent.width - 2 * Metrics.space8
                    icon: "keyboard"
                    text: modelData.name ?? ""
                    value: modelData.code ?? ""
                    selected: index === root._currentIndex
                    onClicked: {
                        if (root.greeter) {
                            root.greeter.selectKeyboard(index);
                            root.greeter.closePanel();
                        }
                    }
                }
            }
        }
    }
}
