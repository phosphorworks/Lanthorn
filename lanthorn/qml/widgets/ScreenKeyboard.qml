// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// Accessible pre-login on-screen keyboard. Keys never take keyboard focus so
// tapping keys keeps focus on the active prompt or username input field and
// mutates input through GreeterAppController helpers without logging text.
Surface {
    id: root

    objectName: "screenKeyboard"

    property GreeterAppController greeter: null
    property bool shifted: false
    property bool symbols: false

    readonly property bool _busy: greeter !== null && (greeter.phase === "checking" || greeter.phase === "open")
    readonly property bool _locked: greeter !== null && greeter.phase === "locked"
    readonly property bool _inputAllowed: greeter !== null && !_busy && !_locked && greeter.page !== "all"
    readonly property real _keyGap: Metrics.space6
    readonly property real _keyHeight: Math.max(Metrics.fieldHeight, Metrics.targetMin)
    readonly property real _innerWidth: Math.max(0, width - 2 * padding)
    readonly property real _unitKeyWidth: Math.max(16, (_innerWidth - 9 * _keyGap) / 10)

    readonly property list<string> _row1: symbols ? ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0"] : (shifted ? ["Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"] : ["q", "w", "e", "r", "t", "y", "u", "i", "o", "p"])
    readonly property list<string> _row2: symbols ? ["@", "#", "$", "%", "&", "*", "-", "_", "="] : (shifted ? ["A", "S", "D", "F", "G", "H", "J", "K", "L"] : ["a", "s", "d", "f", "g", "h", "j", "k", "l"])
    readonly property list<string> _row3: symbols ? ["!", "?", "/", ":", ";", ".", ","] : (shifted ? ["Z", "X", "C", "V", "B", "N", "M"] : ["z", "x", "c", "v", "b", "n", "m"])

    function _typeChar(ch: string): void {
        if (!_inputAllowed || !greeter)
            return;
        greeter.appendKeyText(ch);
        if (shifted && !symbols)
            shifted = false;
    }

    color: greeter && greeter.failed ? Theme.surface : Theme.shellSurface
    padding: Metrics.pad
    implicitWidth: 680
    implicitHeight: keyColumn.implicitHeight + 2 * padding
    focus: false
    activeFocusOnTab: false
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("On-screen keyboard")

    component KeyButton: Rectangle {
        id: keyBtn

        property string label: ""
        property string accessibleName: label
        property bool highlighted: false
        property bool checkable: false
        property bool toggled: false
        property bool subtle: false
        property bool keyEnabled: true

        signal activated

        enabled: keyBtn.keyEnabled
        implicitHeight: root._keyHeight
        height: root._keyHeight
        radius: Metrics.radiusControl - 1
        border.width: toggled ? Metrics.lineWidth : 0
        border.color: Theme.accent
        color: {
            if (highlighted)
                return Theme.accent;
            if (toggled)
                return Theme.track;
            if (subtle)
                return keyEnabled && hover.hovered ? Theme.track : Theme.hover;
            return keyEnabled && hover.hovered ? Theme.track : Theme.field;
        }
        opacity: Theme.disabledOpacity(keyBtn)
        scale: tap.pressed && keyEnabled && !Motion.reduced ? Metrics.pressScale : 1
        focus: false
        activeFocusOnTab: false

        Accessible.role: Accessible.Button
        Accessible.name: accessibleName
        Accessible.checkable: keyBtn.checkable
        Accessible.checked: keyBtn.checkable && keyBtn.toggled
        Accessible.onPressAction: if (keyEnabled)
            activated()

        Behavior on scale {
            enabled: !Motion.reduced

            SnapSpring {
                epsilon: 0.002
            }
        }

        Behavior on color {
            enabled: !Motion.reduced

            Tint {}
        }

        HoverHandler {
            id: hover
        }

        TapHandler {
            id: tap

            enabled: keyBtn.keyEnabled
            onTapped: keyBtn.activated()
        }

        Text {
            anchors.centerIn: parent
            width: Math.max(0, parent.width - Metrics.space4)
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: keyBtn.label
            textFormat: Text.PlainText
            color: keyBtn.highlighted ? Theme.ink : Theme.text
            font.family: Metrics.fontUi
            font.pixelSize: keyBtn.label.length > 1 ? Metrics.textBody : Metrics.textRow
            font.weight: Metrics.weightStrong
        }
    }

    Column {
        id: keyColumn

        width: parent.width
        spacing: root._keyGap

        // Row 1: 10 character keys.
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root._keyGap

            Repeater {
                model: 10

                KeyButton {
                    required property int index
                    readonly property string keyText: root._row1[index]

                    objectName: "oskKey_" + keyText
                    width: root._unitKeyWidth
                    label: keyText
                    accessibleName: keyText
                    keyEnabled: root._inputAllowed
                    onActivated: root._typeChar(keyText)
                }
            }
        }

        // Row 2: 9 character keys centered.
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root._keyGap

            Repeater {
                model: 9

                KeyButton {
                    required property int index
                    readonly property string keyText: root._row2[index]

                    objectName: "oskKey_" + keyText
                    width: root._unitKeyWidth
                    label: keyText
                    accessibleName: keyText
                    keyEnabled: root._inputAllowed
                    onActivated: root._typeChar(keyText)
                }
            }
        }

        // Row 3: Shift + 7 character keys + Backspace.
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root._keyGap

            KeyButton {
                objectName: "oskShiftKey"
                width: root._unitKeyWidth * 1.5 + root._keyGap * 0.5
                label: root.symbols ? qsTr("Shift") : (root.shifted ? qsTr("SHIFT") : qsTr("Shift"))
                accessibleName: qsTr("Shift")
                checkable: true
                subtle: true
                toggled: !root.symbols && root.shifted
                keyEnabled: root._inputAllowed && !root.symbols
                onActivated: root.shifted = !root.shifted
            }

            Repeater {
                model: 7

                KeyButton {
                    required property int index
                    readonly property string keyText: root._row3[index]

                    objectName: "oskKey_" + keyText
                    width: root._unitKeyWidth
                    label: keyText
                    accessibleName: keyText
                    keyEnabled: root._inputAllowed
                    onActivated: root._typeChar(keyText)
                }
            }

            KeyButton {
                objectName: "oskBackspaceKey"
                width: root._unitKeyWidth * 1.5 + root._keyGap * 0.5
                label: "\u232b"
                accessibleName: qsTr("Backspace")
                subtle: true
                keyEnabled: root._inputAllowed
                onActivated: if (root.greeter)
                    root.greeter.backspaceInput()
            }
        }

        // Row 4: Mode switch, Clear, Space, Hide, Submit.
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root._keyGap

            KeyButton {
                objectName: "oskModeKey"
                width: root._unitKeyWidth * 1.4
                label: root.symbols ? qsTr("ABC") : qsTr("123")
                accessibleName: root.symbols ? qsTr("Letters") : qsTr("Numbers and symbols")
                checkable: true
                subtle: true
                toggled: root.symbols
                keyEnabled: root._inputAllowed
                onActivated: {
                    root.symbols = !root.symbols;
                    root.shifted = false;
                }
            }

            KeyButton {
                objectName: "oskClearKey"
                width: root._unitKeyWidth * 1.3
                label: qsTr("Clear")
                accessibleName: qsTr("Clear")
                subtle: true
                keyEnabled: root._inputAllowed
                onActivated: if (root.greeter)
                    root.greeter.clearInput()
            }

            KeyButton {
                objectName: "oskSpaceKey"
                width: Math.max(root._unitKeyWidth, root._innerWidth - (root._unitKeyWidth * 5.5 + 4 * root._keyGap))
                label: qsTr("Space")
                accessibleName: qsTr("Space")
                keyEnabled: root._inputAllowed
                onActivated: root._typeChar(" ")
            }

            KeyButton {
                objectName: "oskHideKey"
                width: root._unitKeyWidth * 1.3
                label: qsTr("Hide")
                accessibleName: qsTr("Hide keyboard")
                subtle: true
                keyEnabled: root.greeter !== null
                onActivated: if (root.greeter)
                    root.greeter.screenKeyboard = false
            }

            KeyButton {
                objectName: "oskSubmitKey"
                width: root._unitKeyWidth * 1.5
                label: "\u21b5"
                accessibleName: qsTr("Submit")
                highlighted: true
                keyEnabled: root._inputAllowed
                onActivated: if (root.greeter)
                    root.greeter.submit()
            }
        }
    }
}
