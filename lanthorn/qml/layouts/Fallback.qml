// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// Safe recovery layout shown when a layout or widget mod fails to load.
// Uses zero registry calls, zero GreeterSlot instances, zero wallpaper image,
// zero custom palette or shaders, and a solid Theme.surface card so a broken
// mod never locks the user out.
Item {
    id: layout

    objectName: "fallbackLayout"

    property GreeterAppController greeter: null
    property string failedName: ""

    readonly property bool _busy: greeter !== null && (greeter.phase === "checking" || greeter.phase === "open")
    readonly property bool _locked: greeter !== null && greeter.phase === "locked"
    readonly property string _displayFailedName: failedName !== "" ? failedName : (greeter && greeter.failedModName !== "" ? greeter.failedModName : qsTr("unknown"))
    property bool _editingUser: false

    function _syncUserField(): void {
        if (!greeter || _editingUser)
            return;
        const next = greeter.hasCurrentAccount ? greeter.currentUsername : greeter.typedName;
        if (userField.text !== next)
            userField.text = next;
    }

    function _syncSessionPicker(): void {
        if (!greeter)
            return;
        if (sessionPicker.value !== greeter.currentSessionIndex)
            sessionPicker.value = greeter.currentSessionIndex;
    }

    // Writes the text of the prompt, which can be a password. Qt sends a text that a new one replaces to the
    // accessibility bus, in plain text, so clear() comes first. But clear() keeps the text for Undo, also for another
    // account. Only a new text ends the history.
    function _writePrompt(text: string): void {
        field.clear();
        if (text !== "") {
            field.insert(0, text);
            return;
        }
        field.text = " ";
        field.text = "";
    }

    function takeFocus(): void {
        if (userField.text.trim() === "")
            userField.forceActiveFocus();
        else
            field.forceActiveFocus();
    }

    Component.onCompleted: {
        if (greeter) {
            _writePrompt(greeter.draft);
            _syncUserField();
            _syncSessionPicker();
        }
    }

    Connections {
        target: layout.greeter

        function onDraftChanged(): void {
            if (layout.greeter && field.text !== layout.greeter.draft)
                layout._writePrompt(layout.greeter.draft);
        }

        // Also when the field is empty: its history can have the text of another account.
        function onDraftWiped(): void {
            layout._writePrompt("");
        }

        function onCurrentUserChanged(): void {
            layout._syncUserField();
        }

        function onTypedNameChanged(): void {
            layout._syncUserField();
        }

        function onEntryModeChanged(): void {
            layout._syncUserField();
        }

        function onCurrentSessionChanged(): void {
            layout._syncSessionPicker();
        }

        function onActiveInputFieldChanged(): void {
            if (layout.greeter && !layout.greeter.captureMode && layout.greeter.activeInputField === "draft")
                field.forceActiveFocus();
        }
    }

    Column {
        anchors.centerIn: parent
        width: Math.min(400, Math.max(280, parent.width - 2 * Metrics.pageMargin))
        spacing: Metrics.gapLoose

        InlineMessage {
            id: modNotice

            objectName: "fallbackNotice"
            width: parent.width
            kind: "warning"
            text: qsTr("The mod \"%1\" did not load.").arg(layout._displayFailedName)
        }

        // Solid Theme.surface (never shell glass or shaders).
        Rectangle {
            width: parent.width
            height: form.implicitHeight + 2 * Metrics.padCard
            radius: Metrics.radiusSurface
            color: Theme.surface
            border.width: Metrics.lineWidth
            border.color: Theme.line

            Column {
                id: form

                x: Metrics.padCard
                y: Metrics.padCard
                width: parent.width - 2 * Metrics.padCard
                spacing: Metrics.gapLoose

                InputField {
                    id: userField

                    objectName: "fallbackUserField"
                    width: parent.width
                    placeholderText: qsTr("User name")
                    enabled: !layout._busy
                    Accessible.role: Accessible.EditableText
                    Accessible.name: qsTr("User name")
                    onActiveFocusChanged: if (activeFocus && layout.greeter)
                        layout.greeter.activeInputField = "username"
                    onTextEdited: {
                        if (!layout.greeter)
                            return;
                        const edited = text;
                        layout._editingUser = true;
                        if (layout.greeter.entryMode !== "name")
                            layout.greeter.askManualName();
                        layout.greeter.typedName = edited;
                        layout._editingUser = false;
                    }
                    onAccepted: {
                        if (layout.greeter && text.trim() !== "")
                            layout.greeter.submitUsername(text);
                        field.forceActiveFocus();
                    }
                }

                InputField {
                    id: field

                    objectName: "fallbackPromptField"
                    width: parent.width
                    placeholderText: layout.greeter ? layout.greeter.promptText : qsTr("Password")
                    echoMode: layout.greeter && !layout.greeter.promptSecret ? TextInput.Normal : TextInput.Password
                    enabled: !layout._busy && (!layout.greeter || layout.greeter.phase !== "locked")
                    Accessible.role: Accessible.EditableText
                    Accessible.name: placeholderText
                    onActiveFocusChanged: if (activeFocus && layout.greeter)
                        layout.greeter.activeInputField = "draft"
                    onTextEdited: if (layout.greeter)
                        layout.greeter.draft = text
                    onAccepted: if (layout.greeter)
                        layout.greeter.submit()

                    Spinner {
                        anchors.right: parent.right
                        anchors.rightMargin: Metrics.space12
                        anchors.verticalCenter: parent.verticalCenter
                        visible: layout.greeter !== null && layout.greeter.phase === "checking"
                    }
                }

                InlineMessage {
                    width: parent.width
                    visible: layout.greeter !== null && layout.greeter.message !== ""
                    kind: layout.greeter && layout.greeter.messageKind === "error" ? "error" : "info"
                    text: layout.greeter ? layout.greeter.message : ""
                }

                Flickable {
                    width: parent.width
                    height: sessionPicker.implicitHeight + 2 * Metrics.focusOffset
                    visible: layout.greeter !== null && layout.greeter.sessions.length > 0
                    contentWidth: Math.max(width, sessionPicker.implicitWidth + 2 * Metrics.focusOffset)
                    contentHeight: height
                    clip: true
                    interactive: contentWidth > width
                    boundsBehavior: Flickable.StopAtBounds

                    Segmented {
                        id: sessionPicker

                        objectName: "fallbackSessionPicker"
                        x: Metrics.focusOffset
                        y: Metrics.focusOffset
                        label: qsTr("Session")
                        options: layout.greeter ? layout.greeter.sessions.map((session, index) => ({
                                    "value": index,
                                    "text": session.name
                                })) : []
                        onPicked: value => {
                            if (layout.greeter)
                                layout.greeter.selectSessionByIndex(value);
                        }
                    }
                }

                Item {
                    width: parent.width
                    height: login.height

                    Row {
                        spacing: Metrics.gap

                        PushButton {
                            objectName: "fallbackRestartButton"
                            flat: true
                            text: qsTr("Restart")
                            Accessible.role: Accessible.Button
                            Accessible.name: text
                            onClicked: if (layout.greeter)
                                layout.greeter.requestPowerAction("reboot")
                        }
                        PushButton {
                            objectName: "fallbackShutdownButton"
                            flat: true
                            text: qsTr("Shut down")
                            Accessible.role: Accessible.Button
                            Accessible.name: text
                            onClicked: if (layout.greeter)
                                layout.greeter.requestPowerAction("poweroff")
                        }
                    }

                    PushButton {
                        id: login

                        objectName: "fallbackLoginButton"
                        anchors.right: parent.right
                        highlighted: true
                        text: qsTr("Log in")
                        enabled: !layout._busy && !layout._locked
                        Accessible.role: Accessible.Button
                        Accessible.name: text
                        onClicked: if (layout.greeter)
                            layout.greeter.submit()
                    }
                }
            }
        }
    }
}
