// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor_works.lanthorn

// "user" widget: account selector (avatar row, side-panel list, searchable
// full list, or manual username entry) and multi-step PAM prompt flow.
Item {
    id: root

    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "free"
    property string form: "card"
    property int shown: 5

    readonly property var _users: greeter ? greeter.users : []
    readonly property bool _list: form === "list"
    readonly property bool _left: form === "plain" || _list
    readonly property bool _named: greeter !== null && greeter.entryMode === "name"
    readonly property bool _all: greeter !== null && greeter.page === "all" && !_named
    readonly property bool _busy: greeter !== null && (greeter.phase === "checking" || greeter.phase === "open")
    readonly property bool _locked: greeter !== null && greeter.phase === "locked"
    readonly property bool _many: _users.length > shown
    readonly property var _row: _many ? _users.slice(0, shown - 1) : _users
    readonly property var _found: {
        const text = search.text.trim().toLowerCase();
        const list = [];
        for (let i = 0; i < _users.length && list.length < 6; ++i) {
            const user = _users[i];
            const disp = (user.displayName ?? "").toLowerCase();
            const uname = (user.username ?? "").toLowerCase();
            if (text === "" || disp.includes(text) || uname.includes(text)) {
                list.push({
                    "index": i,
                    "user": user
                });
            }
        }
        return list;
    }

    property real _shake: 0
    property bool _jump: false

    function takeFocus(): void {
        if (_all)
            search.forceActiveFocus();
        else if (_named && greeter && greeter.typedName === "")
            nameField.forceActiveFocus();
        else if (_locked)
            root.forceActiveFocus();
        else
            field.forceActiveFocus();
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

    function _refocus(): void {
        if (greeter && !greeter.captureMode)
            Qt.callLater(takeFocus);
    }

    implicitWidth: 320
    implicitHeight: column.implicitHeight

    Component.onCompleted: {
        if (greeter) {
            _writePrompt(greeter.draft);
            nameField.text = greeter.typedName;
        }
    }

    Connections {
        target: root.greeter

        function onRefused(): void {
            if (Motion.reduced || !root.greeter || !root.greeter.animated)
                return;
            root._jump = true;
            root._shake = Metrics.space12;
            root._jump = false;
            root._shake = 0;
        }

        function onDraftChanged(): void {
            if (root.greeter && field.text !== root.greeter.draft)
                root._writePrompt(root.greeter.draft);
        }

        // Also when the field is empty: its history can have the text of another account.
        function onDraftWiped(): void {
            root._writePrompt("");
        }

        function onTypedNameChanged(): void {
            if (root.greeter && nameField.text !== root.greeter.typedName)
                nameField.text = root.greeter.typedName;
        }

        function onActiveInputFieldChanged(): void {
            if (root.greeter && !root.greeter.captureMode && root.greeter.activeInputField === "draft" && !root._all && !root._locked)
                field.forceActiveFocus();
        }

        function onPageChanged(): void {
            search.clear();
            root._refocus();
        }

        function onCurrentUserChanged(): void {
            root._refocus();
        }

        function onEntryModeChanged(): void {
            root._refocus();
        }
    }

    Behavior on _shake {
        enabled: !root._jump && !Motion.reduced

        SpringAnimation {
            spring: Motion.springFor(Motion.snapOmega, 0.25)
            damping: Motion.dampingFor(Motion.snapOmega, 0.25)
            epsilon: 0.05
        }
    }

    component Person: Item {
        id: person

        required property int index
        required property var modelData

        readonly property bool _current: root.greeter !== null && index === root.greeter.currentUserIndex
        readonly property bool _pressable: root._users.length > 1 && !root._busy
        property bool _keyboard: false
        readonly property bool visualFocus: activeFocus && _keyboard

        onActiveFocusChanged: _keyboard = activeFocus && !tap.pressed
        width: plate.size
        height: 56
        activeFocusOnTab: _pressable
        scale: tap.pressed && _pressable && !Motion.reduced ? Metrics.pressScale : 1

        Accessible.role: Accessible.RadioButton
        Accessible.name: modelData.displayName ?? modelData.username ?? ""
        Accessible.checkable: true
        Accessible.checked: _current
        Accessible.onPressAction: if (root.greeter && !root._busy)
            root.greeter.selectUserByIndex(index)

        Keys.onReturnPressed: if (root.greeter && !root._busy)
            root.greeter.selectUserByIndex(index)
        Keys.onEnterPressed: if (root.greeter && !root._busy)
            root.greeter.selectUserByIndex(index)
        Keys.onSpacePressed: if (root.greeter && !root._busy)
            root.greeter.selectUserByIndex(index)

        Behavior on scale {
            enabled: !Motion.reduced

            SnapSpring {
                epsilon: 0.002
            }
        }

        Avatar {
            id: plate

            anchors.verticalCenter: parent.verticalCenter
            name: person.modelData.displayName ?? person.modelData.username ?? ""
            size: person._current ? 56 : 36
            width: size
            height: size
            tone: person._current ? Theme.accent : Theme.muted

            Behavior on size {
                enabled: root.greeter !== null && root.greeter.animated && !Motion.reduced

                FlowSpring {}
            }

            Rectangle {
                anchors.fill: parent
                radius: parent.radius
                color: Theme.hover
                visible: hover.hovered && person._pressable && !person._current
            }

            FocusRing {
                target: person
                around: plate.radius
            }
        }

        HoverHandler {
            id: hover
        }

        TapHandler {
            id: tap

            enabled: person._pressable
            onTapped: if (root.greeter)
                root.greeter.selectUserByIndex(person.index)
        }
    }

    Column {
        id: column

        width: root.width
        spacing: Metrics.gapLoose

        // Accounts as a row of avatar plates.
        Row {
            anchors.horizontalCenter: root._left ? undefined : parent.horizontalCenter
            visible: !root._list && !root._named && !root._all
            spacing: Metrics.gapLoose

            Repeater {
                model: root._row

                Person {}
            }

            IconButton {
                anchors.verticalCenter: parent.verticalCenter
                iconName: "more"
                text: qsTr("All accounts")
                enabled: !root._busy
                Accessible.role: Accessible.Button
                Accessible.name: text
                onClicked: if (root.greeter)
                    root.greeter.page = "all"
            }
        }

        // Active account display name and open-session badge.
        Row {
            anchors.horizontalCenter: root._left ? undefined : parent.horizontalCenter
            visible: !root._list && !root._named && !root._all && root.greeter !== null && root.greeter.hasCurrentAccount
            spacing: Metrics.gap

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.greeter && root.greeter.hasCurrentAccount ? (root.greeter.currentAccount.displayName ?? root.greeter.currentUsername) : ""
                textFormat: Text.PlainText
                color: Theme.text
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textHeading
                font.weight: Metrics.weightStrong
            }

            Chip {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.greeter !== null && root.greeter.hasCurrentAccount && root.greeter.currentAccount.sessionOpen === true
                text: qsTr("Session open")
            }
        }

        // Accounts as rows (side-panel form).
        Column {
            width: parent.width
            visible: root._list && !root._named && !root._all

            Repeater {
                model: root._row

                ListRow {
                    required property int index
                    required property var modelData

                    width: parent.width
                    icon: "user"
                    text: modelData.displayName ?? modelData.username ?? ""
                    value: modelData.sessionOpen === true ? qsTr("Session open") : ""
                    selected: root.greeter !== null && index === root.greeter.currentUserIndex
                    enabled: !root._busy
                    onClicked: if (root.greeter)
                        root.greeter.selectUserByIndex(index)
                }
            }

            ListRow {
                width: parent.width
                icon: "more"
                text: qsTr("All accounts")
                enabled: !root._busy
                onClicked: if (root.greeter)
                    root.greeter.page = "all"
            }
        }

        // Searchable full account list.
        Column {
            width: parent.width
            visible: root._all
            spacing: Metrics.gap

            Row {
                width: parent.width
                spacing: Metrics.gap

                IconButton {
                    id: allBack

                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "back"
                    text: qsTr("Back")
                    Accessible.role: Accessible.Button
                    Accessible.name: text
                    onClicked: if (root.greeter)
                        root.greeter.page = "main"
                }

                SearchField {
                    id: search

                    width: parent.width - allBack.width - parent.spacing
                    placeholderText: root._users.length === 1 ? qsTr("Search 1 account") : qsTr("Search %n accounts", "", root._users.length)
                }
            }

            Column {
                width: parent.width

                Repeater {
                    model: root._found

                    ListRow {
                        required property var modelData

                        width: parent.width
                        icon: "user"
                        text: modelData.user.displayName ?? modelData.user.username ?? ""
                        value: modelData.user.sessionOpen === true ? qsTr("Session open") : (modelData.user.username ?? "")
                        selected: root.greeter !== null && modelData.index === root.greeter.currentUserIndex
                        enabled: !root._busy
                        onClicked: if (root.greeter)
                            root.greeter.selectUserByIndex(modelData.index)
                    }
                }

                EmptyState {
                    width: parent.width
                    visible: root._found.length === 0
                    iconName: "user"
                    text: qsTr("No accounts")
                }

                ListRow {
                    width: parent.width
                    icon: "edit"
                    text: qsTr("Other account")
                    enabled: !root._busy
                    onClicked: if (root.greeter)
                        root.greeter.askManualName()
                }
            }
        }

        // Manual username entry.
        Row {
            width: parent.width
            visible: root._named
            spacing: Metrics.gap

            IconButton {
                id: nameBack

                anchors.verticalCenter: parent.verticalCenter
                visible: root._users.length > 0
                iconName: "back"
                text: qsTr("Accounts")
                enabled: !root._busy
                Accessible.role: Accessible.Button
                Accessible.name: text
                onClicked: if (root.greeter)
                    root.greeter.selectUserByIndex(Math.max(0, root.greeter.currentUserIndex))
            }

            InputField {
                id: nameField

                objectName: "manualUsernameField"
                width: parent.width - (nameBack.visible ? nameBack.width + parent.spacing : 0)
                placeholderText: qsTr("User name")
                enabled: !root._busy
                Accessible.role: Accessible.EditableText
                Accessible.name: qsTr("User name")
                onActiveFocusChanged: if (activeFocus && root.greeter)
                    root.greeter.activeInputField = "username"
                onTextEdited: if (root.greeter)
                    root.greeter.typedName = text
                onAccepted: {
                    if (root.greeter && text.trim() !== "")
                        root.greeter.submitUsername(text);
                    field.forceActiveFocus();
                }
            }
        }

        // Completed PAM prompt chips.
        Row {
            anchors.horizontalCenter: root._left ? undefined : parent.horizontalCenter
            visible: root.greeter !== null && root.greeter.completedPrompts.length > 0 && !root._all
            spacing: Metrics.gap

            Repeater {
                model: root.greeter ? root.greeter.completedPrompts : []

                Chip {
                    required property string modelData

                    text: modelData
                    iconName: "check"
                    tone: "success"
                }
            }
        }

        // Active PAM prompt field and explicit submit button.
        Row {
            width: parent.width
            visible: !root._locked && !root._all
            spacing: Metrics.gap

            transform: Translate {
                x: root._shake
            }

            InputField {
                id: field

                objectName: "promptField"
                width: parent.width - send.width - parent.spacing
                placeholderText: root.greeter ? root.greeter.promptText : qsTr("Password")
                echoMode: root.greeter && !root.greeter.promptSecret ? TextInput.Normal : TextInput.Password
                enabled: !root._busy && !root._locked
                rightPadding: Metrics.space12 + Metrics.iconSize + Metrics.space8
                Accessible.role: Accessible.EditableText
                Accessible.name: placeholderText
                onActiveFocusChanged: if (activeFocus && root.greeter)
                    root.greeter.activeInputField = "draft"
                onTextEdited: if (root.greeter)
                    root.greeter.draft = text
                onAccepted: if (root.greeter)
                    root.greeter.submit()

                Rectangle {
                    anchors.fill: parent
                    radius: Metrics.radiusControl + 2
                    color: "transparent"
                    border.width: Metrics.focusWidth
                    border.color: Theme.danger
                    opacity: root.greeter !== null && root.greeter.phase === "error" ? 1 : 0

                    Behavior on opacity {
                        enabled: root.greeter !== null && root.greeter.animated

                        Fade {}
                    }
                }

                Icon {
                    objectName: "capsLockIcon"
                    anchors.right: parent.right
                    anchors.rightMargin: Metrics.space12
                    anchors.verticalCenter: parent.verticalCenter
                    name: "capsLock"
                    color: Theme.warning
                    visible: root.greeter !== null && root.greeter.capsLock && !root._busy && !wrong.visible
                }

                // With reduced motion the field does not shake; show a static error icon.
                Icon {
                    id: wrong

                    objectName: "reducedMotionErrorIcon"
                    anchors.right: parent.right
                    anchors.rightMargin: Metrics.space12
                    anchors.verticalCenter: parent.verticalCenter
                    name: "error"
                    color: Theme.danger
                    visible: root.greeter !== null && root.greeter.phase === "error" && Motion.reduced
                }

                Icon {
                    anchors.right: parent.right
                    anchors.rightMargin: Metrics.space12
                    anchors.verticalCenter: parent.verticalCenter
                    name: "check"
                    color: Theme.success
                    visible: root.greeter !== null && root.greeter.phase === "open"
                }

                Spinner {
                    anchors.right: parent.right
                    anchors.rightMargin: Metrics.space12
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.greeter !== null && root.greeter.phase === "checking"
                }
            }

            IconButton {
                id: send

                objectName: "submitButton"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "arrowRight"
                text: qsTr("Log in")
                enabled: !root._busy
                Accessible.role: Accessible.Button
                Accessible.name: text
                onClicked: if (root.greeter)
                    root.greeter.submit()
            }
        }

        // Lockout duration or remaining attempts chips.
        Row {
            anchors.horizontalCenter: root._left ? undefined : parent.horizontalCenter
            visible: !root._all && root.greeter !== null && (root._locked || (root.greeter.phase === "error" && root.greeter.attemptsLeft >= 0))
            spacing: Metrics.gap

            Chip {
                visible: root._locked
                iconName: "lock"
                tone: "danger"
                text: root.greeter ? qsTr("%1 min").arg(Math.ceil(root.greeter.lockedFor / 60)) : ""

                Accessible.name: qsTr("Account locked, %1").arg(text)
            }

            Chip {
                visible: !root._locked && root.greeter !== null && root.greeter.attemptsLeft >= 0
                iconName: "warning"
                tone: "warning"
                text: {
                    const left = root.greeter ? root.greeter.attemptsLeft : 0;
                    return left === 1 ? qsTr("1 attempt left") : qsTr("%n attempts left", "", left);
                }
            }
        }

        // Verbatim PAM info or error message.
        InlineMessage {
            objectName: "pamMessage"
            width: parent.width
            visible: !root._all && root.greeter !== null && root.greeter.message !== ""
            kind: root.greeter && root.greeter.messageKind === "error" ? "error" : "info"
            text: root.greeter ? root.greeter.message : ""
        }
    }
}
