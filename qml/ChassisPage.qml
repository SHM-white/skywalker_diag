import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick3D
import QtCore
import SkyWalker.Diag

Item {
    id: page
    property var statuses: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    property real yaw: 32
    property real pitch: -20
    property real distance: 150
    property bool autoRejected: false
    property int warmupFrames: 0
    property int sampledFrames: 0
    property int slowFrames: 0
    readonly property bool canRender: viewport.GraphicsInfo.api !== GraphicsInfo.Software
                                      && viewport.GraphicsInfo.api !== GraphicsInfo.Null
    readonly property bool autoDetail: canRender && !Theme.mobile && Backend.chassisDetailCandidate()
                                       && !autoRejected
    readonly property bool detailed: prefs.quality === 2 || (prefs.quality === 0 && autoDetail)
    readonly property var corners: ["左前", "右前", "左后", "右后"]
    readonly property var gimbalGroups: [
        { topName: "大 Yaw", topIndex: 8, bottomName: "小 Yaw", bottomIndex: 9 },
        { topName: "Pitch", topIndex: 10, bottomName: "拨弹盘", bottomIndex: 13 },
        { topName: "左摩擦轮", topIndex: 11, bottomName: "右摩擦轮", bottomIndex: 12 }
    ]

    Settings {
        id: prefs
        category: "Chassis3D"
        property int quality: 0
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
    function resetView() {
        yaw = 32
        pitch = -20
        distance = 150
    }
    function zoom(factor) {
        distance = Math.max(60, Math.min(320, distance * factor))
    }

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
        anchors.fill: parent
        spacing: 7
        RowLayout {
            Layout.fillWidth: true
            Label { text: "整车电机 · 只读"; color: Theme.muted; Layout.fillWidth: true; elide: Text.ElideRight }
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
            Layout.minimumHeight: 200
            color: Theme.field
            radius: 8
            clip: true
            View3D {
                id: viewport
                anchors.fill: parent
                visible: page.canRender
                camera: camera
                environment: SceneEnvironment {
                    backgroundMode: SceneEnvironment.Transparent
                    antialiasingMode: SceneEnvironment.NoAA
                }

                Node {
                    position: Qt.vector3d(0, 22, 0)
                    eulerRotation: Qt.vector3d(page.pitch, page.yaw, 0)
                    PerspectiveCamera { id: camera; z: page.distance; clipNear: 1; clipFar: 1000 }
                }
                DirectionalLight { eulerRotation: Qt.vector3d(-48, -35, 0); brightness: 1.15 }
                DirectionalLight { eulerRotation: Qt.vector3d(-12, 155, 0); brightness: 0.42 }
                Model {
                    geometry: ChassisGeometry {
                        id: chassisMesh
                        detailed: page.detailed
                    }
                    materials: PrincipledMaterial {
                        baseColor: "#63758a"
                        roughness: 0.9
                        cullMode: Material.NoCulling
                    }
                }
                Repeater3D {
                    model: chassisMesh.anchors
                    delegate: Model {
                        required property vector3d modelData
                        required property int index
                        source: "#Sphere"
                        position: modelData
                        scale: Qt.vector3d(0.041, 0.041, 0.041)
                        materials: PrincipledMaterial {
                            lighting: PrincipledMaterial.NoLighting
                            baseColor: page.stateColor(page.statuses[index])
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
            Label {
                anchors.left: parent.left; anchors.top: parent.top; anchors.margins: 8
                visible: page.canRender
                text: page.detailed ? "CAD" : "低精度"
                color: Theme.text
            }
            Row {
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
                property real startDistance: 150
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
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 45
                    radius: 5
                    color: Theme.field
                    Column {
                        anchors.fill: parent
                        anchors.margins: 4
                        spacing: 1
                        Label {
                            text: page.corners[tile.index] + "舵向 · " + page.stateLabel(page.statuses[tile.index])
                            color: page.stateColor(page.statuses[tile.index]); font.pixelSize: 11
                        }
                        Label {
                            text: page.corners[tile.index] + "驱动 · " + page.stateLabel(page.statuses[tile.index + 4])
                            color: page.stateColor(page.statuses[tile.index + 4]); font.pixelSize: 11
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
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 45
                    radius: 5
                    color: Theme.field
                    Column {
                        anchors.fill: parent
                        anchors.margins: 4
                        spacing: 1
                        Label {
                            text: gimbalTile.modelData.topName + " · " + page.stateLabel(page.statuses[gimbalTile.modelData.topIndex])
                            color: page.stateColor(page.statuses[gimbalTile.modelData.topIndex]); font.pixelSize: 11
                        }
                        Label {
                            text: gimbalTile.modelData.bottomName + " · " + page.stateLabel(page.statuses[gimbalTile.modelData.bottomIndex])
                            color: page.stateColor(page.statuses[gimbalTile.modelData.bottomIndex]); font.pixelSize: 11
                        }
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            text: !Backend.online ? "连接底盘或云台诊断口后显示对应电机状态。当前未收到数据。"
                : (Backend.view.mock ? "模拟数据  ·  " : "")
                  + "绿：在线   红：离线或反馈无效   灰：未收到、超时或当前板卡无此通道"
            wrapMode: Text.Wrap
            color: Theme.muted
            font.pixelSize: 11
        }
    }
}
