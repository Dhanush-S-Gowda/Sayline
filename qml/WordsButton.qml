import QtQuick
import QtQuick.Shapes
import QtQuick.Templates as T

// A quiet button for the header: a pencil over a line. Never takes focus.
T.AbstractButton {
    id: button
    implicitWidth: 24
    implicitHeight: 24
    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    Accessible.name: "Edit your words"

    readonly property color ink: down || hovered ? "#f2f2f4" : "#80ffffff"

    background: Rectangle {
        radius: height / 2
        color: button.down ? "#33ffffff" : (button.hovered ? "#1fffffff" : "transparent")
        antialiasing: true
    }
    contentItem: Item {
        Shape {
            anchors.centerIn: parent
            width: 14
            height: 14
            preferredRendererType: Shape.CurveRenderer

            ShapePath {   // the pencil
                strokeColor: button.ink
                strokeWidth: 1.3
                fillColor: "transparent"
                joinStyle: ShapePath.RoundJoin
                capStyle: ShapePath.RoundCap
                PathSvg { path: "M 2 10 L 2.8 7.2 L 8.8 1.2 L 10.8 3.2 L 4.8 9.2 Z M 7.4 2.6 L 9.4 4.6" }
            }
            ShapePath {   // what it writes on
                strokeColor: button.ink
                strokeWidth: 1.3
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathSvg { path: "M 2 12.8 L 12 12.8" }
            }
        }
    }
}
