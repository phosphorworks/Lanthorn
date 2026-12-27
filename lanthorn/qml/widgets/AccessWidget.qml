// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "access" widget: pre-login accessibility toggles persisted across greeter
// runs (large text, high contrast, screen reader, screen keyboard, reduced motion).
BarChip {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "bar"
    property string form: ""

    text: qsTr("Accessibility")
    icons: ["eye"]
    focusPolicy: Qt.TabFocus
    active: greeter !== null && greeter.openPanel === "access"
    Accessible.role: Accessible.Button
    Accessible.name: text

    onClicked: if (greeter)
        greeter.togglePanel("access")

    Component.onCompleted: if (panelHost)
        panelHost.attachPanel("access", root, panel)
    Component.onDestruction: if (panelHost)
        panelHost.detachPanel("access", root)

    Component {
        id: panel

        Grid {
            width: 2 * 168 + Metrics.gap + 2 * Metrics.pad
            padding: Metrics.pad
            columns: 2
            spacing: Metrics.gap

            Tile {
                objectName: "accessLargeTextTile"
                width: 168
                icon: "fontLarger"
                text: qsTr("Large text")
                checked: root.greeter !== null && root.greeter.largeText
                onToggled: if (root.greeter)
                    root.greeter.largeText = !root.greeter.largeText
            }
            Tile {
                objectName: "accessHighContrastTile"
                width: 168
                icon: "contrast"
                text: qsTr("High contrast")
                checked: root.greeter !== null && root.greeter.highContrast
                onToggled: if (root.greeter)
                    root.greeter.highContrast = !root.greeter.highContrast
            }
            Tile {
                objectName: "accessScreenReaderTile"
                width: 168
                icon: "volume"
                text: qsTr("Screen reader")
                checked: root.greeter !== null && root.greeter.screenReader
                onToggled: if (root.greeter)
                    root.greeter.screenReader = !root.greeter.screenReader
            }
            Tile {
                objectName: "accessScreenKeyboardTile"
                width: 168
                icon: "keyboard"
                text: qsTr("Screen keyboard")
                checked: root.greeter !== null && root.greeter.screenKeyboard
                onToggled: if (root.greeter)
                    root.greeter.screenKeyboard = !root.greeter.screenKeyboard
            }
            Tile {
                objectName: "accessReducedMotionTile"
                width: 168
                icon: "activity"
                text: qsTr("Reduced motion")
                checked: root.greeter !== null && root.greeter.reducedMotion
                onToggled: if (root.greeter)
                    root.greeter.reducedMotion = !root.greeter.reducedMotion
            }
        }
    }
}
