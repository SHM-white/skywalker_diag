import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick3D
import QtCore
import SkyWalker.Diag

Item {
    id: page
    implicitHeight: overview.implicitHeight
    property var statuses: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    property real yaw: 34
    property real pitch: -22
    property real distance: 152
    property bool autoRejected: false
    property int warmupFrames: 0
    property int sampledFrames: 0
    property int slowFrames: 0
    property int hoveredMotor: -1
    property int selectedMotor: -1
    property var projectedPoints: []
    property var frontPoint: ({ x: 0, y: 0, visible: false })
    readonly property int activeMotor: hoveredMotor >= 0 ? hoveredMotor : selectedMotor
    readonly property bool canRender: viewport.GraphicsInfo.api !== GraphicsInfo.Software
                                      && viewport.GraphicsInfo.api !== GraphicsInfo.Null
    readonly property bool autoDetail: canRender && !Theme.mobile && Backend.chassisDetailCandidate()
                                       && !autoRejected
    readonly property bool detailed: prefs.quality === 2 || (prefs.quality === 0 && autoDetail)
    readonly property var corners: ["左前", "右前", "左后", "右后"]
    readonly property var motorMeta: [
        { shortName: "左前舵", fullName: "左前舵向", channel: "swerve.steer0_angle", dy: -18 },
        { shortName: "右前舵", fullName: "右前舵向", channel: "swerve.steer1_angle", dy: -18 },
        { shortName: "左后舵", fullName: "左后舵向", channel: "swerve.steer2_angle", dy: -18 },
        { shortName: "右后舵", fullName: "右后舵向", channel: "swerve.steer3_angle", dy: -18 },
        { shortName: "左前驱", fullName: "左前驱动", channel: "swerve.drive0_vel",   dy: 16 },
        { shortName: "右前驱", fullName: "右前驱动", channel: "swerve.drive1_vel",   dy: 16 },
        { shortName: "左后驱", fullName: "左后驱动", channel: "swerve.drive2_vel",   dy: 16 },
        { shortName: "右后驱", fullName: "右后驱动", channel: "swerve.drive3_vel",   dy: 16 },
        { shortName: "大Yaw",  fullName: "大 Yaw",  channel: "motor.bigyaw_torque", dy: 14 },
        { shortName: "小Yaw",  fullName: "小 Yaw",  channel: "motor.yaw_vel",       dy: -6 },
        { shortName: "Pitch",  fullName: "Pitch",   channel: "motor.pitch_vel",     dy: -16 },
        { shortName: "左摩擦", fullName: "左摩擦轮", channel: "shooter.fric_l_vel",  dy: -18 },
        { shortName: "右摩擦", fullName: "右摩擦轮", channel: "shooter.fric_r_vel",  dy: -18 },
        { shortName: "拨弹盘", fullName: "拨弹盘",   channel: "shooter.dial_vel",    dy: -16 }
    ]
    readonly property var gimbalGroups: [
        { topName: "大 Yaw", topIndex: 8, bottomName: "小 Yaw", bottomIndex: 9 },
        { topName: "Pitch", topIndex: 10, bottomName: "拨弹盘", bottomIndex: 13 },
        { topName: "左摩擦轮", topIndex: 11, bottomName: "右摩擦轮", bottomIndex: 12 }
    ]

    Settings {
        id: prefs
        category: "Chassis3D"
        property int quality: 0
        property bool showLabels: true
    }

    function stateColor(state) {
        return state === 1 ? "#39db9c" : state === 2 ? "#fb6578" : "#8999a8"
    }
    function stateLabel(state) {
        return state === 1 ? "在线" : state === 2 ? "无有效反馈" : "未知"
    }
    function refreshStatus() {
        let next = Backend.chassisStatus()
        for (let i = 0; i < next.length; ++i) {
            if (next[i] !== statuses[i]) {
                statuses = next
                return
            }
        }
    }
    function updateProjections() {
        if (!canRender || !chassisMesh.ready || viewport.width <= 0 || viewport.height <= 0) {
            projectedPoints = []
            frontPoint = { x: 0, y: 0, visible: false }
            return
        }
        const center = viewport.mapFrom3DScene(Qt.vector3d(0, 22, 0))
        const pts = []
        const anchors = chassisMesh.anchors
        for (let i = 0; i < anchors.length; ++i) {
            const p = viewport.mapFrom3DScene(anchors[i])
            const visible = p.z > 0 && p.x >= -20 && p.x <= viewport.width + 20
                            && p.y >= -20 && p.y <= viewport.height + 20
            let dx = p.x - center.x
            let dy = p.y - center.y
            const len = Math.hypot(dx, dy)
            const push = i >= 8 ? 20 : 18
            const ox = len > 1 ? (dx / len) * push : (i % 2 === 0 ? -18 : 18)
            const oy = (motorMeta[i] ? motorMeta[i].dy : 0) + (len > 1 ? (dy / len) * 6 : 0)
            pts.push({ x: p.x, y: p.y, ox: ox, oy: oy, visible: visible })
        }
        projectedPoints = pts
        const fp = viewport.mapFrom3DScene(Qt.vector3d(0, 1.5, 34))
        frontPoint = {
            x: fp.x, y: fp.y,
            visible: fp.z > 0 && fp.x >= 16 && fp.x <= viewport.width - 16
                     && fp.y >= 16 && fp.y <= viewport.height - 16
        }
    }
    function resetView() {
        yaw = 34
        pitch = -22
        distance = 152
    }
    function zoom(factor) {
        distance = Math.max(60, Math.min(320, distance * factor))
    }

    onYawChanged: Qt.callLater(updateProjections)
    onPitchChanged: Qt.callLater(updateProjections)
    onDistanceChanged: Qt.callLater(updateProjections)

    Timer { interval: 200; repeat: true; running: page.visible; triggeredOnStart: true; onTriggered: page.refreshStatus() }
    Connections {
        target: Backend
        function onConnectionChanged() { page.refreshStatus() }
    }
    // Automatic mode gives CAD a short frame-time probe only while moving
    // the view. Manual CAD is never overridden, and idle does not spin a loop.
    FrameAnimation {
        running: page.visible && prefs.quality === 0 && page.autoDetail
                 && (orbit.active || zoomPinch.active) && page.sampledFrames < 18
        onTriggered: {
            if (++page.warmupFrames < 5)
                return
            ++page.sampledFrames
            if (frameTime > 0.030)
                ++page.slowFrames
            if (page.sampledFrames === 18 && page.slowFrames >= 9)
                page.autoRejected = true
        }
    }

    ColumnLayout {
        id: overview
        anchors.fill: parent
        spacing: 7
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Label { text: "整车电机 · 只读"; color: Theme.text; font.weight: Font.DemiBold; font.pixelSize: 15; Layout.fillWidth: true; elide: Text.ElideRight }
            ActionButton {
                text: "标注"
                compact: true
                checked: prefs.showLabels
                hint: "显示或隐藏 3D 电机位置标注"
                onClicked: prefs.showLabels = !prefs.showLabels
            }
            ComboBox {
                model: ["自动", "低精度", "CAD"]
                currentIndex: prefs.quality
                Accessible.name: "模型精度"
                onActivated: prefs.quality = currentIndex
            }
            ActionButton { text: "复位"; compact: true; onClicked: page.resetView() }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: page.width < 545 ? 260 : 210
            Layout.preferredHeight: Layout.minimumHeight
            color: Theme.field
            radius: 8
            clip: true
            View3D {
                id: viewport
                anchors.fill: parent
                visible: page.canRender
                camera: camera
                onWidthChanged: Qt.callLater(page.updateProjections)
                onHeightChanged: Qt.callLater(page.updateProjections)
                Component.onCompleted: Qt.callLater(page.updateProjections)
                environment: SceneEnvironment {
                    backgroundMode: SceneEnvironment.Transparent
                    antialiasingMode: SceneEnvironment.MSAA
                    antialiasingQuality: SceneEnvironment.Medium
                }

                Node {
                    position: Qt.vector3d(0, 22, 0)
                    eulerRotation: Qt.vector3d(page.pitch, page.yaw, 0)
                    PerspectiveCamera { id: camera; z: page.distance; clipNear: 1; clipFar: 1000 }
                }
                DirectionalLight { eulerRotation: Qt.vector3d(-46, -32, 0); brightness: 1.25; color: "#f6f9ff" }
                DirectionalLight { eulerRotation: Qt.vector3d(-18, 145, 0); brightness: 0.55; color: "#b6d0eb" }
                DirectionalLight { eulerRotation: Qt.vector3d(20, -140, 0); brightness: 0.30; color: "#7ba0c4" }

                // Subtle ground forward arrow (+Z = robot front)
                Node {
                    Model {
                        source: "#Cone"
                        position: Qt.vector3d(0, 0.9, 30.5)
                        eulerRotation: Qt.vector3d(90, 0, 0)
                        scale: Qt.vector3d(0.036, 0.055, 0.012)
                        materials: PrincipledMaterial {
                            lighting: PrincipledMaterial.NoLighting
                            baseColor: "#2da68d"
                            opacity: 0.85
                        }
                    }
                    Model {
                        source: "#Cube"
                        position: Qt.vector3d(0, 0.8, 25.5)
                        scale: Qt.vector3d(0.012, 0.004, 0.065)
                        materials: PrincipledMaterial {
                            lighting: PrincipledMaterial.NoLighting
                            baseColor: "#2da68d"
                            opacity: 0.55
                        }
                    }
                }

                Model {
                    geometry: ChassisGeometry {
                        id: chassisMesh
                        detailed: page.detailed
                        onGeometryChanged: Qt.callLater(page.updateProjections)
                    }
                    materials: PrincipledMaterial {
                        baseColor: "#768ca3"
                        roughness: 0.52
                        metalness: 0.25
                        cullMode: Material.NoCulling
                    }
                }

                // Dual-layer precision motor beacons (compact core + soft outer halo)
                Repeater3D {
                    model: chassisMesh.anchors
                    delegate: Node {
                        id: beacon
                        required property vector3d modelData
                        required property int index
                        readonly property int st: page.statuses[index] || 0
                        readonly property bool highlighted: page.activeMotor === index
                        readonly property color dotColor: page.stateColor(st)
                        position: modelData

                        Model {
                            source: "#Sphere"
                            readonly property real s: beacon.highlighted ? 0.023 : beacon.st === 2 ? 0.019 : 0.014
                            scale: Qt.vector3d(s, s, s)
                            materials: PrincipledMaterial {
                                lighting: PrincipledMaterial.NoLighting
                                baseColor: beacon.highlighted ? "#ffffff" : beacon.dotColor
                            }
                        }
                        Model {
                            source: "#Sphere"
                            readonly property real hs: beacon.highlighted ? 0.044 : beacon.st === 2 ? 0.035 : 0.024
                            scale: Qt.vector3d(hs, hs, hs)
                            materials: PrincipledMaterial {
                                lighting: PrincipledMaterial.NoLighting
                                baseColor: beacon.dotColor
                                opacity: beacon.highlighted ? 0.48 : beacon.st === 2 ? 0.36 : 0.24
                            }
                        }
                    }
                }
            }

            // 2D projected HUD overlay: front indicator + motor callout pills
            Item {
                anchors.fill: parent
                visible: page.canRender && chassisMesh.ready
                clip: true

                // Front direction badge
                Rectangle {
                    visible: page.frontPoint.visible
                    x: Math.round(page.frontPoint.x - width / 2)
                    y: Math.round(page.frontPoint.y - height / 2)
                    width: frontLabel.implicitWidth + 12
                    height: 18
                    radius: 9
                    color: "#cc102522"
                    border.color: "#2da68d"
                    border.width: 1
                    Text {
                        id: frontLabel
                        anchors.centerIn: parent
                        text: "▲ 前"
                        color: "#5eead4"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                }

                Repeater {
                    model: page.projectedPoints.length
                    delegate: Item {
                        id: markerHud
                        required property int index
                        readonly property var pt: page.projectedPoints[index] || ({ x: 0, y: 0, ox: 0, oy: 0, visible: false })
                        readonly property var meta: page.motorMeta[index] || ({ shortName: "", fullName: "", channel: "" })
                        readonly property int st: page.statuses[index] || 0
                        readonly property bool highlighted: page.activeMotor === index
                        readonly property color stColor: page.stateColor(st)
                        visible: pt.visible && (prefs.showLabels || highlighted)
                        z: highlighted ? 20 : st === 2 ? 10 : 1

                        // Exact 3D anchor pin dot
                        Rectangle {
                            x: Math.round(markerHud.pt.x - 3)
                            y: Math.round(markerHud.pt.y - 3)
                            width: 6
                            height: 6
                            radius: 3
                            color: markerHud.stColor
                            border.color: "#0b1118"
                            border.width: 1
                        }

                        // Callout badge pill offset gently outward from anchor
                        Rectangle {
                            id: pill
                            readonly property bool narrow: viewport.width < 545
                            // Keep left/right pairs together, including the reversed pair at 11/12.
                            readonly property int slotIndex: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 11][markerHud.index]
                            readonly property real targetX: markerHud.pt.x + markerHud.pt.ox - width / 2
                            readonly property real targetY: markerHud.pt.y + markerHud.pt.oy - height / 2
                            x: narrow ? (slotIndex % 2 ? viewport.width - width - 6 : 6)
                                      : Math.round(Math.max(4, Math.min(viewport.width - width - 4, targetX)))
                            y: narrow ? 30 + Math.floor(slotIndex / 2) * Math.min(32, Math.floor((viewport.height - 106) / 6))
                                      : Math.round(Math.max(24, Math.min(viewport.height - height - 28, targetY)))
                            width: pillRow.implicitWidth + 10
                            height: 18
                            radius: 9
                            color: markerHud.highlighted ? "#ee172638" : "#c80e1620"
                            border.color: markerHud.highlighted ? "#e2e8f0"
                                          : markerHud.st === 2 ? "#fb6578"
                                          : markerHud.st === 1 ? "#2b6f5c" : "#324152"
                            border.width: markerHud.highlighted ? 1.5 : 1

                            Row {
                                id: pillRow
                                anchors.centerIn: parent
                                spacing: 4
                                Rectangle {
                                    width: 6
                                    height: 6
                                    radius: 3
                                    anchors.verticalCenter: parent.verticalCenter
                                    color: markerHud.stColor
                                }
                                Text {
                                    text: markerHud.meta.shortName
                                    color: markerHud.highlighted ? "#ffffff" : "#d8e4f0"
                                    font.pixelSize: 10
                                    font.weight: markerHud.highlighted ? Font.DemiBold : Font.Normal
                                }
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: page.hoveredMotor = markerHud.index
                                onExited: if (page.hoveredMotor === markerHud.index) page.hoveredMotor = -1
                                onClicked: page.selectedMotor = (page.selectedMotor === markerHud.index ? -1 : markerHud.index)
                            }
                        }
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: !page.canRender || !chassisMesh.ready
                text: page.canRender ? "模型资源无法加载" : "当前图形后端不支持 3D，可查看下方状态"
                color: Theme.muted
            }
            Rectangle {
                anchors.left: parent.left; anchors.top: parent.top; anchors.margins: 8
                visible: page.canRender
                width: modeTag.implicitWidth + 12
                height: 20
                radius: 4
                color: "#b00e1620"
                Text {
                    id: modeTag
                    anchors.centerIn: parent
                    text: page.detailed ? "CAD" : "低精度"
                    color: Theme.muted
                    font.pixelSize: 11
                }
            }
            // Active/hovered motor detail chip (bottom-left of 3D viewport)
            Rectangle {
                anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 8
                visible: page.activeMotor >= 0
                width: Math.min(parent.width - zoomControls.width - 22, motorDescription.implicitWidth + 29)
                height: 24
                radius: 6
                color: "#e0111a26"
                border.color: page.activeMotor >= 0 ? page.stateColor(page.statuses[page.activeMotor]) : Theme.line
                Row {
                    id: infoChip
                    anchors.centerIn: parent
                    spacing: 6
                    Rectangle {
                        width: 7; height: 7; radius: 4
                        anchors.verticalCenter: parent.verticalCenter
                        color: page.activeMotor >= 0 ? page.stateColor(page.statuses[page.activeMotor]) : Theme.subtle
                    }
                    Text {
                        id: motorDescription
                        width: Math.max(0, infoChip.parent.width - 29)
                        elide: Text.ElideMiddle
                        text: page.activeMotor >= 0
                              ? (page.motorMeta[page.activeMotor].fullName + "  ·  "
                                 + page.motorMeta[page.activeMotor].channel + "  ·  "
                                 + page.stateLabel(page.statuses[page.activeMotor]))
                              : ""
                        color: Theme.text
                        font.pixelSize: 11
                        font.family: Theme.mono
                    }
                }
            }
            Row {
                id: zoomControls
                anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 6
                spacing: 4
                visible: page.canRender
                ActionButton { text: "−"; compact: true; Accessible.name: "缩小"; onClicked: page.zoom(1.17) }
                ActionButton { text: "+"; compact: true; Accessible.name: "放大"; onClicked: page.zoom(0.85) }
            }
            DragHandler {
                id: orbit
                target: null
                acceptedButtons: Qt.LeftButton
                property real startYaw: 0
                property real startPitch: 0
                onActiveChanged: if (active) {
                    startYaw = page.yaw
                    startPitch = page.pitch
                }
                onActiveTranslationChanged: if (active) {
                    page.yaw = startYaw - activeTranslation.x * 0.45
                    page.pitch = Math.max(-82, Math.min(50, startPitch - activeTranslation.y * 0.45))
                }
            }
            PinchHandler {
                id: zoomPinch
                target: null
                minimumPointCount: 2
                maximumPointCount: 2
                property real startDistance: 152
                onActiveChanged: if (active) startDistance = page.distance
                onActiveScaleChanged: if (active)
                    page.distance = Math.max(60, Math.min(320, startDistance / activeScale))
            }
            WheelHandler {
                target: null
                onWheel: function(event) { page.zoom(Math.pow(0.88, event.angleDelta.y / 120)) }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 545 ? 2 : 4
            columnSpacing: 5
            rowSpacing: 4
            Repeater {
                model: 4
                delegate: Rectangle {
                    id: tile
                    required property int index
                    readonly property bool topHot: page.activeMotor === tile.index
                    readonly property bool botHot: page.activeMotor === tile.index + 4
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 46
                    radius: 5
                    color: Theme.field
                    border.color: (topHot || botHot) ? Theme.accent : "transparent"
                    border.width: 1
                    Column {
                        anchors.fill: parent
                        anchors.margins: 4
                        spacing: 1
                        Item {
                            width: parent.width; height: 18
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: page.corners[tile.index] + "舵向 · " + page.stateLabel(page.statuses[tile.index])
                                color: tile.topHot ? "#ffffff" : page.stateColor(page.statuses[tile.index])
                                font.pixelSize: 11
                                font.weight: tile.topHot ? Font.DemiBold : Font.Normal
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: page.hoveredMotor = tile.index
                                onExited: if (page.hoveredMotor === tile.index) page.hoveredMotor = -1
                                onClicked: page.selectedMotor = (page.selectedMotor === tile.index ? -1 : tile.index)
                            }
                        }
                        Item {
                            width: parent.width; height: 18
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: page.corners[tile.index] + "驱动 · " + page.stateLabel(page.statuses[tile.index + 4])
                                color: tile.botHot ? "#ffffff" : page.stateColor(page.statuses[tile.index + 4])
                                font.pixelSize: 11
                                font.weight: tile.botHot ? Font.DemiBold : Font.Normal
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: page.hoveredMotor = tile.index + 4
                                onExited: if (page.hoveredMotor === tile.index + 4) page.hoveredMotor = -1
                                onClicked: page.selectedMotor = (page.selectedMotor === tile.index + 4 ? -1 : tile.index + 4)
                            }
                        }
                    }
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            columns: page.width < 420 ? 1 : 3
            columnSpacing: 5
            rowSpacing: 4
            Repeater {
                model: page.gimbalGroups
                delegate: Rectangle {
                    id: gimbalTile
                    required property var modelData
                    readonly property bool topHot: page.activeMotor === modelData.topIndex
                    readonly property bool botHot: page.activeMotor === modelData.bottomIndex
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 46
                    radius: 5
                    color: Theme.field
                    border.color: (topHot || botHot) ? Theme.accent : "transparent"
                    border.width: 1
                    Column {
                        anchors.fill: parent
                        anchors.margins: 4
                        spacing: 1
                        Item {
                            width: parent.width; height: 18
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: gimbalTile.modelData.topName + " · " + page.stateLabel(page.statuses[gimbalTile.modelData.topIndex])
                                color: gimbalTile.topHot ? "#ffffff" : page.stateColor(page.statuses[gimbalTile.modelData.topIndex])
                                font.pixelSize: 11
                                font.weight: gimbalTile.topHot ? Font.DemiBold : Font.Normal
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: page.hoveredMotor = gimbalTile.modelData.topIndex
                                onExited: if (page.hoveredMotor === gimbalTile.modelData.topIndex) page.hoveredMotor = -1
                                onClicked: page.selectedMotor = (page.selectedMotor === gimbalTile.modelData.topIndex ? -1 : gimbalTile.modelData.topIndex)
                            }
                        }
                        Item {
                            width: parent.width; height: 18
                            Label {
                                anchors.verticalCenter: parent.verticalCenter
                                text: gimbalTile.modelData.bottomName + " · " + page.stateLabel(page.statuses[gimbalTile.modelData.bottomIndex])
                                color: gimbalTile.botHot ? "#ffffff" : page.stateColor(page.statuses[gimbalTile.modelData.bottomIndex])
                                font.pixelSize: 11
                                font.weight: gimbalTile.botHot ? Font.DemiBold : Font.Normal
                            }
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: page.hoveredMotor = gimbalTile.modelData.bottomIndex
                                onExited: if (page.hoveredMotor === gimbalTile.modelData.bottomIndex) page.hoveredMotor = -1
                                onClicked: page.selectedMotor = (page.selectedMotor === gimbalTile.modelData.bottomIndex ? -1 : gimbalTile.modelData.bottomIndex)
                            }
                        }
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            text: !Backend.online ? "连接底盘或云台诊断口后显示对应电机状态。悬停或点击任意电机可定位。"
                : (Backend.view.mock ? "模拟数据  ·  " : "")
                  + "绿：在线   红：离线或反馈无效   灰：未收到或当前板卡无此通道   ·   悬停/点击定位"
            wrapMode: Text.Wrap
            color: Theme.muted
            font.pixelSize: 11
        }
    }
}
