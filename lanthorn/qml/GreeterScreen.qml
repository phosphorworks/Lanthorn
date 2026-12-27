// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import org.phosphor.surface
import org.phosphor_works.lanthorn

// One output of Lanthorn: wallpaper, contrast-preserving wash, layout loader
// (with immediate Fallback.qml recovery on any Loader.Error), and the fused
// ShellBody bar/drawer for the active output. Secondary outputs render the
// wallpaper and centered clock only.
Item {
    id: screen

    property GreeterAppController greeter: null
    property string outputName: ""
    property string colorScheme: "dark"
    property real zoom: 1

    readonly property bool isActiveOutput: !greeter || greeter.activeOutputName === "" || outputName === "" || greeter.activeOutputName === outputName
    readonly property string stage: greeter ? greeter.stage : "greeter"
    readonly property bool failed: greeter ? greeter.failed : false
    readonly property string requestedLayoutId: greeter ? greeter.activeLayoutId : "centered"
    readonly property bool _login: stage === "greeter"
    readonly property bool _session: stage === "session"
    readonly property bool _animated: greeter ? greeter.animated : false
    readonly property bool _motion: _animated && !Motion.reduced
    readonly property real _zoom: zoom * (greeter && greeter.largeText ? 1.25 : 1)
    readonly property real _logicalWidth: _zoom > 0 ? width / _zoom : width
    readonly property real _logicalHeight: _zoom > 0 ? height / _zoom : height
    readonly property url _source: {
        if (!greeter)
            return "";
        if (failed)
            return Qt.resolvedUrl("layouts/Fallback.qml");
        return greeter.resolveLayoutSource(requestedLayoutId, Math.round(_logicalWidth), Math.round(_logicalHeight));
    }
    readonly property Item _layout: layoutLoader.item as Item
    readonly property var _layoutObj: layoutLoader.item
    readonly property bool _layoutBare: _layoutObj && !failed && _layoutObj.hasOwnProperty("bare") && _layoutObj.bare === true
    readonly property real wash: greeter && !failed ? greeter.computeWash(Theme.desktop, Theme.muted, Theme.accent, _layoutBare, greeter.backdropLuminanceLow, greeter.backdropLuminanceHigh) : 0.5
    readonly property real washHigh: Math.max(wash, 0.85)
    readonly property real washNow: _session || failed ? 0 : (greeter && greeter.highContrast ? washHigh : wash)
    property real _wash: washNow
    readonly property real leaveScale: Motion.reduced ? 1 : 0.97

    readonly property rect _sessionBar: Qt.rect(Metrics.screenInset, Metrics.screenInset - Metrics.space2, Math.max(0, content.width - 2 * Metrics.screenInset), Metrics.barHeight)
    readonly property rect _greeterBar: _layoutObj && !failed && _layoutObj.hasOwnProperty("bar") ? _layoutObj.bar : _sessionBar
    readonly property string _edge: _layoutObj && !failed && !_session && _layoutObj.hasOwnProperty("edge") ? _layoutObj.edge : "top"
    readonly property real _away: stage === "boot" ? (_edge === "bottom" ? 1 : -1) * (Metrics.barHeight + 2 * Metrics.screenInset) : 0
    readonly property rect _bar: _session ? _sessionBar : _greeterBar
    property real _barX: _bar.x
    property real _barY: _bar.y + _away
    property real _barW: _bar.width
    property real _barH: _bar.height

    property real _fly: _session ? 1 : 0
    property point _flyFrom: Qt.point(0, 0)
    readonly property bool _flying: _session && _motion && _hadClock && _fly < 0.985
    property bool _hadClock: false

    // Per-screen panel registration (avoids cross-output collisions).
    property var _panelParts: ({})
    property Component _panel: null
    property Item _panelSource: null

    property url _frontWallpaper: ""
    property url _backWallpaper: ""
    property real _blend: 1

    readonly property url _currentWallpaper: greeter && !failed ? greeter.wallpaperSource : ""
    readonly property string _openPanel: greeter ? greeter.openPanel : ""
    readonly property bool _showKeyboard: isActiveOutput && _login && greeter !== null && greeter.screenKeyboard
    readonly property bool _shaderChainActive: isActiveOutput && !failed && greeter !== null && !greeter.highContrast && greeter.shaderDecorationChain.length > 0
    readonly property Item _activePanelSource: _panelParts[_openPanel] ? _panelParts[_openPanel].chip : null
    readonly property Component _activePanelContent: _panelParts[_openPanel] ? _panelParts[_openPanel].content : null

    function attachPanel(id: string, chip: Item, content: Component): void {
        const next = Object.assign({}, _panelParts);
        next[id] = {
            "chip": chip,
            "content": content
        };
        _panelParts = next;
        if (_openPanel === id) {
            _panelSource = chip;
            _panel = content;
        }
    }

    function detachPanel(id: string, chip: Item): void {
        if (!_panelParts[id] || _panelParts[id].chip !== chip)
            return;
        const next = Object.assign({}, _panelParts);
        delete next[id];
        _panelParts = next;
        if (_panelSource === chip) {
            _panelSource = null;
            _panel = null;
        }
    }

    function takeFocus(): void {
        if (_layoutObj && _layoutObj.takeFocus)
            _layoutObj.takeFocus();
    }

    clip: true
    focus: isActiveOutput

    Component.onCompleted: {
        _frontWallpaper = _currentWallpaper;
        if (_activePanelSource)
            _panelSource = _activePanelSource;
        if (_activePanelContent)
            _panel = _activePanelContent;
    }

    Keys.onEscapePressed: event => {
        if (greeter && greeter.openPanel !== "") {
            event.accepted = true;
            greeter.closePanel();
            takeFocus();
        }
    }

    onStageChanged: {
        if (stage !== "session")
            return;
        if (greeter)
            greeter.closePanel();
        const clock = _layoutObj && !failed && _layoutObj.hasOwnProperty("clock") ? _layoutObj.clock : null;
        _hadClock = clock !== null;
        if (clock)
            _flyFrom = content.mapFromItem(clock, 0, 0);
    }

    on_ActivePanelContentChanged: {
        if (_activePanelContent)
            _panel = _activePanelContent;
    }
    on_ActivePanelSourceChanged: {
        if (_activePanelSource)
            _panelSource = _activePanelSource;
    }
    on_OpenPanelChanged: {
        if (_openPanel === "" && isActiveOutput && greeter && !greeter.captureMode)
            takeFocus();
    }

    on_CurrentWallpaperChanged: {
        if (!_animated) {
            _frontWallpaper = _currentWallpaper;
            _blend = 1;
            return;
        }
        _backWallpaper = _frontWallpaper;
        _frontWallpaper = _currentWallpaper;
        lookFade.stop();
        _blend = 0;
        lookFade.start();
    }

    // Drive Phosphor.Design Theme & Motion from the active output only.
    Binding {
        target: Theme
        property: "followDesktop"
        when: screen.isActiveOutput
        restoreMode: Binding.RestoreNone
        value: false
    }
    Binding {
        target: Theme
        property: "scheme"
        when: screen.isActiveOutput
        restoreMode: Binding.RestoreNone
        value: screen.colorScheme
    }
    Binding {
        target: Theme
        property: "palette"
        when: screen.isActiveOutput
        restoreMode: Binding.RestoreNone
        value: screen.failed || !screen.greeter ? ({}) : screen.greeter.paletteRoles
    }
    Binding {
        target: Theme
        property: "backdropLuminance"
        when: screen.isActiveOutput && screen.greeter !== null
        restoreMode: Binding.RestoreNone
        value: screen.failed ? -1 : screen.greeter.washedLuminance(screen.greeter.backdropLuminance, Theme.desktop, screen._wash)
    }
    Binding {
        target: Theme
        property: "backdropLuminanceLow"
        when: screen.isActiveOutput && screen.greeter !== null
        restoreMode: Binding.RestoreNone
        value: screen.failed ? -1 : screen.greeter.washedLuminance(screen.greeter.backdropLuminanceLow, Theme.desktop, screen._wash)
    }
    Binding {
        target: Theme
        property: "backdropLuminanceHigh"
        when: screen.isActiveOutput && screen.greeter !== null
        restoreMode: Binding.RestoreNone
        value: screen.failed ? -1 : screen.greeter.washedLuminance(screen.greeter.backdropLuminanceHigh, Theme.desktop, screen._wash)
    }
    Binding {
        target: Motion
        property: "reduced"
        when: screen.isActiveOutput && screen.greeter !== null
        restoreMode: Binding.RestoreNone
        value: screen.greeter.reducedMotion
    }

    Behavior on _wash {
        enabled: screen._animated

        Fade {
            duration: Motion.glowFade
        }
    }
    Behavior on _barX {
        enabled: screen._motion

        FlowSpring {}
    }
    Behavior on _barY {
        enabled: screen._motion

        FlowSpring {}
    }
    Behavior on _barW {
        enabled: screen._motion

        FlowSpring {}
    }
    Behavior on _barH {
        enabled: screen._motion

        FlowSpring {}
    }
    Behavior on _fly {
        enabled: screen._motion

        FlowSpring {
            epsilon: 0.001
        }
    }

    Fade {
        id: lookFade

        target: screen
        property: "_blend"
        to: 1
        duration: Motion.glowFade
    }

    // Solid ground for fallback mode (zero wallpaper image, zero custom palette).
    Rectangle {
        anchors.fill: parent
        color: Theme.desktop
        visible: screen.failed
    }

    GreeterWallpaper {
        anchors.fill: parent
        visible: !screen.failed && screen._blend < 1
        source: screen.failed ? "" : screen._backWallpaper
    }

    GreeterWallpaper {
        anchors.fill: parent
        visible: !screen.failed
        opacity: screen._blend
        source: screen.failed ? "" : screen._frontWallpaper
    }

    // Contrast-preserving wash over the wallpaper.
    Rectangle {
        anchors.fill: parent
        color: Theme.desktop
        visible: !screen.failed
        opacity: screen._wash
    }

    Item {
        id: content

        width: screen._logicalWidth
        height: screen._logicalHeight
        scale: screen._zoom
        transformOrigin: Item.TopLeft

        // Tapping outside an open panel closes it; tapping a secondary output activates it.
        TapHandler {
            onTapped: {
                if (!screen.greeter)
                    return;
                if (!screen.isActiveOutput && screen.outputName !== "") {
                    screen.greeter.activeOutputName = screen.outputName;
                } else {
                    screen.greeter.closePanel();
                }
            }
        }

        // Secondary output: wallpaper and centered clock only.
        GreeterSlot {
            id: secondaryClock

            objectName: "secondaryClockSlot"
            anchors.centerIn: parent
            visible: !screen.isActiveOutput && !screen.failed
            widget: !screen.isActiveOutput && !screen.failed ? "clock" : ""
            greeter: screen.greeter
            opacity: screen._login ? 1 : 0

            Behavior on opacity {
                enabled: screen._animated

                Fade {}
            }
        }

        Loader {
            id: layoutLoader

            objectName: "layoutLoader"
            width: parent.width
            height: Math.max(0, parent.height - (screenKeyboard.visible ? screenKeyboard.height + Metrics.screenInset : 0))
            active: screen.isActiveOutput
            opacity: screen._login ? 1 : 0
            y: screen.stage === "boot" && !Motion.reduced ? Metrics.space32 : 0
            scale: screen._session ? screen.leaveScale : 1

            property bool _completed: false
            property url _loadedUrl: ""
            property string _loadedFailedName: ""

            function _load(): void {
                if (!_completed || !screen.isActiveOutput || !screen.greeter)
                    return;
                const src = screen._source;
                if (src.toString() === "") {
                    if (!screen.failed)
                        screen.greeter.reportModLoadFailure(screen.requestedLayoutId, qsTr("Layout has no source"));
                    return;
                }
                const nextFailed = screen.failed ? (screen.greeter.failedModName !== "" ? screen.greeter.failedModName : screen.greeter.layoutName(screen.requestedLayoutId)) : "";
                if (_loadedUrl === src && _loadedFailedName === nextFailed && item !== null)
                    return;
                _loadedUrl = src;
                _loadedFailedName = nextFailed;
                const values = {
                    "greeter": screen.greeter
                };
                if (screen.failed)
                    values.failedName = nextFailed;
                setSource(src, values);
            }

            Component.onCompleted: {
                _completed = true;
                _load();
            }
            onActiveChanged: {
                if (active) {
                    _load();
                } else {
                    _loadedUrl = "";
                    _loadedFailedName = "";
                }
            }
            onStatusChanged: {
                if (status === Loader.Error && screen.greeter && !screen.failed) {
                    screen.greeter.reportModLoadFailure(screen.greeter.layoutName(screen.requestedLayoutId), qsTr("Layout failed to load"));
                }
            }
            onLoaded: {
                if (screen.greeter && !screen.greeter.captureMode && screen._layoutObj && screen._layoutObj.takeFocus)
                    screen._layoutObj.takeFocus();
            }

            Connections {
                target: screen

                function on_SourceChanged(): void {
                    layoutLoader._load();
                }
            }

            Behavior on opacity {
                enabled: screen._animated

                Fade {}
            }
            Behavior on y {
                enabled: screen._motion

                FlowSpring {}
            }
            Behavior on scale {
                enabled: screen._motion

                FlowSpring {
                    epsilon: 0.001
                }
            }
        }

        // Optional vetted surface shader decoration over the active layout's
        // shaderAnchor surface. Strictly disabled on Fallback, failed mods,
        // high-contrast mode, and secondary outputs.
        Loader {
            id: shaderDecorationLoader

            objectName: "shaderDecorationLoader"
            anchors.fill: layoutLoader
            scale: layoutLoader.scale
            active: screen._shaderChainActive && layoutLoader.item !== null && (screen._login || layoutLoader.opacity > 0)
            sourceComponent: Component {
                SurfaceDecoration {
                    contentItem: layoutLoader.item as Item
                    decorationChain: screen.greeter ? screen.greeter.shaderDecorationChain : []
                    decorationOuterPadding: screen.greeter ? screen.greeter.shaderOuterPadding : 0
                    surfaceOpacity: layoutLoader.opacity
                    layeredStages: true
                    animationsPaused: Motion.reduced || (screen.greeter !== null && !screen.greeter.animated)
                    onChainHasErrorChanged: {
                        if (chainHasError && screen.greeter) {
                            screen.greeter.recordShaderPackError(qsTr("Surface shader pack '%1' failed to compile").arg(screen.greeter.activeShaderPackId));
                        }
                    }
                }
            }
        }

        Binding {
            target: screen._layout
            property: "barWidth"
            when: screen._layout !== null && !screen.failed && screen._layout.hasOwnProperty("barWidth")
            value: startRow.width + middleRow.width + endRow.width + 2 * Metrics.space8
        }

        ShellBody {
            id: body

            objectName: "shellBody"
            anchors.fill: parent
            visible: screen.isActiveOutput && !screen.failed
            edge: screen._edge
            fused: screen._layoutObj && !screen.failed && screen._layoutObj.hasOwnProperty("fused") ? screen._layoutObj.fused : true
            bar: Qt.rect(screen._barX, screen._barY, screen._barW, screen._barH)
            source: screen._panelSource
            open: screen._login && screen._openPanel !== "" && screen._activePanelSource !== null && screen._activePanelSource === screen._panelSource
            contentWidth: panelLoader.panelItem ? panelLoader.panelItem.width : 0
            contentHeight: panelLoader.panelItem ? Math.max(panelLoader.panelItem.implicitHeight, panelLoader.panelItem.height) : 0

            barContent: [
                Item {
                    anchors.fill: parent
                    opacity: screen._login ? 1 : 0
                    visible: opacity > 0

                    Behavior on opacity {
                        enabled: screen._animated

                        Fade {}
                    }

                    Row {
                        id: startRow

                        x: Metrics.space8
                        height: parent.height
                        spacing: Metrics.space4

                        Repeater {
                            model: screen._layoutObj && !screen.failed && screen._layoutObj.hasOwnProperty("start") ? screen._layoutObj.start : []

                            GreeterSlot {
                                required property string modelData

                                height: parent.height
                                widget: modelData
                                place: "bar"
                                greeter: screen.greeter
                                panelHost: screen
                            }
                        }
                    }

                    Row {
                        id: middleRow

                        anchors.horizontalCenter: parent.horizontalCenter
                        height: parent.height
                        spacing: Metrics.space4

                        Repeater {
                            model: screen._layoutObj && !screen.failed && screen._layoutObj.hasOwnProperty("middle") ? screen._layoutObj.middle : []

                            GreeterSlot {
                                required property string modelData

                                height: parent.height
                                widget: modelData
                                place: "bar"
                                greeter: screen.greeter
                                panelHost: screen
                            }
                        }
                    }

                    Row {
                        id: endRow

                        anchors.right: parent.right
                        anchors.rightMargin: Metrics.space8
                        height: parent.height
                        spacing: Metrics.space4

                        Repeater {
                            model: screen._layoutObj && !screen.failed && screen._layoutObj.hasOwnProperty("end") ? screen._layoutObj.end : []

                            GreeterSlot {
                                required property string modelData

                                height: parent.height
                                widget: modelData
                                place: "bar"
                                greeter: screen.greeter
                                panelHost: screen
                            }
                        }
                    }
                },
                // Session bar preview during handoff transition.
                Item {
                    anchors.fill: parent
                    opacity: screen._session ? 1 : 0
                    visible: opacity > 0

                    Behavior on opacity {
                        enabled: screen._animated

                        Fade {}
                    }

                    Row {
                        x: Metrics.space8
                        height: parent.height
                        spacing: Metrics.space4

                        BarChip {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Launcher")

                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                name: "phosphor"
                                size: Metrics.iconLarge
                                color: Theme.logo
                            }
                        }

                        WorkspaceStrip {
                            anchors.verticalCenter: parent.verticalCenter
                            count: 2
                            occupied: [0]
                        }
                    }

                    BarChip {
                        anchors.centerIn: parent
                        text: qsTr("Calendar")
                        label: screen.greeter ? Qt.formatTime(screen.greeter.now, "HH:mm") : ""
                        opacity: screen._flying ? 0 : 1
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.rightMargin: Metrics.space8
                        height: parent.height
                        spacing: Metrics.space4

                        BarChip {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Quick settings")
                            icons: ["wifi", "volume", "battery"]
                        }
                        BarChip {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Notifications")
                            icons: ["bell"]
                        }
                        BarChip {
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Power")
                            icons: ["power"]
                        }
                    }
                }
            ]

            Loader {
                id: panelLoader

                readonly property Item panelItem: item as Item

                active: screen.isActiveOutput && !screen.failed
                sourceComponent: screen._panel
                onStatusChanged: {
                    if (status === Loader.Error && screen.greeter && !screen.failed) {
                        const failedId = screen._openPanel !== "" ? screen._openPanel : qsTr("panel");
                        screen.greeter.reportModLoadFailure(failedId, qsTr("Widget panel failed to load"));
                    }
                }
            }
        }

        // Large clock flying into the session bar center during handoff.
        Text {
            readonly property real _small: Metrics.textBody / Metrics.textDisplay
            readonly property point _to: Qt.point(screen._sessionBar.x + (screen._sessionBar.width - implicitWidth * _small) / 2, screen._sessionBar.y + (screen._sessionBar.height - implicitHeight * _small) / 2)

            visible: screen._flying
            x: screen._flyFrom.x + (_to.x - screen._flyFrom.x) * screen._fly
            y: screen._flyFrom.y + (_to.y - screen._flyFrom.y) * screen._fly
            scale: 1 + (_small - 1) * screen._fly
            transformOrigin: Item.TopLeft
            text: screen.greeter ? Qt.formatTime(screen.greeter.now, "HH:mm") : ""
            textFormat: Text.PlainText
            color: Theme.text
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textDisplay
            font.weight: Metrics.weightBody
            font.features: {
                "tnum": 1
            }
        }

        // Accessible on-screen keyboard on the active output only (available
        // in both regular layouts and Fallback.qml).
        ScreenKeyboard {
            id: screenKeyboard

            z: 20
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Metrics.screenInset
            width: Math.min(720, Math.max(300, parent.width - 2 * Metrics.screenInset))
            visible: screen._showKeyboard
            greeter: screen.greeter
        }
    }

    // Boot scrim before greeter initialization completes.
    Rectangle {
        anchors.fill: parent
        color: Theme.desktop
        opacity: screen.stage === "boot" ? 1 : 0
        visible: opacity > 0

        Behavior on opacity {
            enabled: screen._animated

            Fade {
                duration: Motion.glowFade
            }
        }
    }
}
