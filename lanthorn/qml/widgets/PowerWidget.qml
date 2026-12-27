// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import Phosphor.Power
import org.phosphor_works.lanthorn

// "power" widget: hosts Phosphor.Power.PowerMenu with "lock" and "logout"
// excluded because no user session is active before login.
BarChip {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "bar"
    property string form: ""

    text: qsTr("Power")
    icons: ["power"]
    focusPolicy: Qt.TabFocus
    active: greeter !== null && greeter.openPanel === "power"
    Accessible.role: Accessible.Button
    Accessible.name: text

    onClicked: if (greeter)
        greeter.togglePanel("power")

    Component.onCompleted: if (panelHost)
        panelHost.attachPanel("power", root, panel)
    Component.onDestruction: if (panelHost)
        panelHost.detachPanel("power", root)

    Component {
        id: panel

        PowerMenu {
            id: powerMenu

            objectName: "greeterPowerMenu"
            session: root.greeter ? root.greeter.sessionHost : null
            excludedActions: ["lock", "logout"]
            onCloseRequested: if (root.greeter)
                root.greeter.closePanel()

            function _activateMenu(): void {
                resetArming();
                if (session)
                    session.refreshCapabilities();
                forceActiveFocus();
            }

            Component.onCompleted: {
                if (root.active)
                    _activateMenu();
            }

            Connections {
                target: root

                function onActiveChanged(): void {
                    if (root.active)
                        powerMenu._activateMenu();
                    else
                        powerMenu.resetArming();
                }
            }
        }
    }
}
