// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

Window {
    id: root

    property GreeterAppController greeter: null
    property string outputName: ""
    property string colorScheme: "dark"

    width: 1280
    height: 800
    visible: true
    color: Theme.desktop
    title: Qt.application.displayName

    GreeterScreen {
        id: screen

        anchors.fill: parent
        greeter: root.greeter
        outputName: root.outputName
        colorScheme: root.colorScheme
    }
}
