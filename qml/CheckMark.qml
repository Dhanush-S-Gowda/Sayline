import QtQuick
import QtQuick.Shapes

// A check that draws itself each time `active` becomes true.
Item {
    id: check
    property bool active: false
    property real progress: 0
    readonly property real first: Math.min(1, progress / 0.36)
    readonly property real second: Math.max(0, (progress - 0.36) / 0.64)

    implicitWidth: 18
    implicitHeight: 18

    onActiveChanged: {
        if (active) {
            draw.restart()
        } else {
            draw.stop()
        }
    }

    SequentialAnimation {
        id: draw
        PropertyAction { target: check; property: "progress"; value: 0 }
        PauseAnimation { duration: 140 }
        NumberAnimation {
            target: check; property: "progress"; to: 1
            duration: 300; easing.type: Easing.OutCubic
        }
    }

    Shape {
        anchors.fill: parent
        visible: check.progress > 0.01
        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        ShapePath {
            fillColor: "transparent"
            strokeColor: "#30d158"
            strokeWidth: 2.2
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            startX: 3; startY: 9.5
            PathLine { x: 3 + 4 * check.first; y: 9.5 + 3.8 * check.first }
            PathLine { x: 7 + 8 * check.second; y: check.second > 0 ? 13.3 - 8.3 * check.second
                                                             : 9.5 + 3.8 * check.first }
        }
    }
}
