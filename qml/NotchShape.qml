import QtQuick
import QtQuick.Shapes

// The one black object: a notch and an open panel are the same path.
// bodyWidth excludes the two concave ears that meet the top edge.
Shape {
    id: shape

    property real bodyWidth: 210
    property real bodyHeight: 34
    property real earRadius: 8
    property real cornerRadius: 14
    property color fill: "#050506"

    readonly property real ear: Math.max(0, Math.min(earRadius, bodyHeight * 0.4))
    // A continuous ("squircle") corner starts earlier than a circular one.
    readonly property real corner: Math.max(0, Math.min(cornerRadius * 1.25,
                                                       bodyHeight - ear, bodyWidth / 2))
    readonly property real handle: corner * 0.38
    readonly property real leftX: ear
    readonly property real rightX: ear + bodyWidth
    readonly property real baseY: bodyHeight

    width: bodyWidth + 2 * ear
    height: bodyHeight
    visible: bodyHeight > 0.5
    preferredRendererType: Shape.CurveRenderer
    antialiasing: true

    ShapePath {
        fillColor: shape.fill
        strokeColor: "transparent"
        strokeWidth: -1
        startX: 0; startY: 0
        PathCubic {
            control1X: shape.ear * 0.55; control1Y: 0
            control2X: shape.leftX; control2Y: shape.ear * 0.45
            x: shape.leftX; y: shape.ear
        }
        PathLine { x: shape.leftX; y: shape.baseY - shape.corner }
        PathCubic {
            control1X: shape.leftX; control1Y: shape.baseY - shape.handle
            control2X: shape.leftX + shape.handle; control2Y: shape.baseY
            x: shape.leftX + shape.corner; y: shape.baseY
        }
        PathLine { x: shape.rightX - shape.corner; y: shape.baseY }
        PathCubic {
            control1X: shape.rightX - shape.handle; control1Y: shape.baseY
            control2X: shape.rightX; control2Y: shape.baseY - shape.handle
            x: shape.rightX; y: shape.baseY - shape.corner
        }
        PathLine { x: shape.rightX; y: shape.ear }
        PathCubic {
            control1X: shape.rightX; control1Y: shape.ear * 0.45
            control2X: shape.width - shape.ear * 0.55; control2Y: 0
            x: shape.width; y: 0
        }
        PathLine { x: 0; y: 0 }
    }

    // Hairline just inside the edge, so the shape still reads on a black screen.
    // It is left open: nothing is stroked along the top of the screen.
    ShapePath {
        fillColor: "transparent"
        strokeColor: "#17ffffff"
        strokeWidth: 1
        capStyle: ShapePath.FlatCap
        startX: 0; startY: -0.5
        PathCubic {
            control1X: shape.ear * 0.55; control1Y: -0.5
            control2X: shape.leftX + 0.5; control2Y: shape.ear * 0.45
            x: shape.leftX + 0.5; y: shape.ear
        }
        PathLine { x: shape.leftX + 0.5; y: shape.baseY - shape.corner }
        PathCubic {
            control1X: shape.leftX + 0.5; control1Y: shape.baseY - shape.handle
            control2X: shape.leftX + shape.handle; control2Y: shape.baseY - 0.5
            x: shape.leftX + shape.corner; y: shape.baseY - 0.5
        }
        PathLine { x: shape.rightX - shape.corner; y: shape.baseY - 0.5 }
        PathCubic {
            control1X: shape.rightX - shape.handle; control1Y: shape.baseY - 0.5
            control2X: shape.rightX - 0.5; control2Y: shape.baseY - shape.handle
            x: shape.rightX - 0.5; y: shape.baseY - shape.corner
        }
        PathLine { x: shape.rightX - 0.5; y: shape.ear }
        PathCubic {
            control1X: shape.rightX - 0.5; control1Y: shape.ear * 0.45
            control2X: shape.width - shape.ear * 0.55; control2Y: -0.5
            x: shape.width; y: -0.5
        }
    }
}
