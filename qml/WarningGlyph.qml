import QtQuick
import QtQuick.Shapes

Item {
    implicitWidth: 18
    implicitHeight: 18
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        ShapePath {
            fillColor: "#ff9f0a"
            strokeColor: "#ff9f0a"
            strokeWidth: 2
            joinStyle: ShapePath.RoundJoin
            startX: 9; startY: 2.5
            PathLine { x: 16.5; y: 15.5 }
            PathLine { x: 1.5; y: 15.5 }
            PathLine { x: 9; y: 2.5 }
        }
    }
    Rectangle { x: 8; y: 6.5; width: 2; height: 5; radius: 1; color: "#1c1000" }
    Rectangle { x: 8; y: 12.8; width: 2; height: 2; radius: 1; color: "#1c1000" }
}
