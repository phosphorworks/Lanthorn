// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import org.phosphor_works.lanthorn

// Slot that instantiates one widget by registry ID. Layouts reference widgets
// only by ID so system mods can replace a widget without editing layouts.
// Any QML load error immediately triggers fallback mode via reportModLoadFailure().
Item {
    id: slot

    property string widget: ""
    property GreeterAppController greeter: null
    property GreeterScreen panelHost: null
    property string place: "free"
    property string form: ""
    property bool stretch: false

    readonly property Item item: loader.item as Item
    readonly property var _itemObj: loader.item
    readonly property bool empty: loader.status !== Loader.Ready
    property bool _completed: false
    property url _loadedUrl: ""

    function _load(): void {
        if (!_completed)
            return;
        if (!greeter || widget === "") {
            _loadedUrl = "";
            loader.source = "";
            return;
        }
        const url = greeter.widgetSource(widget);
        if (url.toString() === "") {
            _loadedUrl = "";
            loader.source = "";
            return;
        }
        if (_loadedUrl === url && _itemObj !== null && _itemObj.greeter === greeter)
            return;
        _loadedUrl = url;
        loader.setSource(url, {
            "greeter": greeter,
            "panelHost": panelHost,
            "place": place,
            "form": form
        });
    }

    implicitWidth: item ? item.implicitWidth : 0
    implicitHeight: item ? item.implicitHeight : 0

    Component.onCompleted: {
        _completed = true;
        _load();
    }
    onWidgetChanged: _load()
    onGreeterChanged: _load()
    onPanelHostChanged: if (_itemObj && _itemObj.hasOwnProperty("panelHost"))
        _itemObj.panelHost = panelHost
    onFormChanged: if (_itemObj && _itemObj.hasOwnProperty("form"))
        _itemObj.form = form
    onPlaceChanged: if (_itemObj && _itemObj.hasOwnProperty("place"))
        _itemObj.place = place

    Loader {
        id: loader

        anchors.verticalCenter: slot.place === "bar" ? parent.verticalCenter : undefined
        onStatusChanged: {
            if (status === Loader.Error && slot.greeter && !slot.greeter.failed) {
                slot.greeter.reportModLoadFailure(slot.widget, qsTr("Widget failed to load"));
            }
        }
    }

    Binding {
        target: loader.item
        property: "width"
        when: slot.stretch && loader.item !== null
        value: slot.width
    }
}
