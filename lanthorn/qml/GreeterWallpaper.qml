// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes
import Phosphor.Design

// Wallpaper layer for one greeter output. Displays the vetted look image when
// present, or falls back to the built-in radial-light desktop ground using
// Theme roles only.
Item {
    id: root

    property url source: ""
    readonly property bool hasImage: source.toString() !== "" && photo.status === Image.Ready

    clip: true

    Rectangle {
        anchors.fill: parent
        color: Theme.desktop
        visible: !root.hasImage
    }

    component Light: ShapePath {
        id: light

        property real cx: 0
        property real cy: 0
        property real reach: 0

        strokeColor: "transparent"
        fillGradient: RadialGradient {
            centerX: light.cx
            centerY: light.cy
            centerRadius: light.reach
            focalX: light.cx
            focalY: light.cy

            GradientStop {
                position: 0
                color: Theme.tint(Theme.accent, 0.2)
            }
            GradientStop {
                position: 1
                color: Theme.tint(Theme.accent, 0)
            }
        }

        PathSvg {
            path: `M0 0H${root.width}V${root.height}H0Z`
        }
    }

    Shape {
        anchors.fill: parent
        visible: !root.hasImage && root.width > 0 && root.height > 0

        Light {
            cx: root.width * 0.3
            cy: root.height * 0.35
            reach: root.height * 0.75
        }
        Light {
            cx: root.width * 0.8
            cy: root.height * 0.75
            reach: root.height * 0.8
        }
    }

    Image {
        id: photo

        anchors.fill: parent
        source: root.source
        fillMode: Image.PreserveAspectCrop
        asynchronous: false
        cache: true
        smooth: true
        visible: root.hasImage
    }
}
