import QtQuick
import QtQuick.Shapes
import QtQuick.Templates as T

// One thing to install: what it is, how far it is. Its height holds still while its state changes.
Item {
    id: row
    objectName: "setupItem"
    property var item: ({})
    property real scaling: 1
    property string sizeText: ""
    readonly property string state_: item.state || "missing"
    readonly property bool installing: state_ === "installing"
    readonly property bool failed: state_ === "failed"
    readonly property real progress: item.progress === undefined ? -1 : item.progress
    readonly property string kind: item.required ? "Required"
        : (item.id === "language" ? "Optional: better punctuation" : "Optional")
    readonly property string stateText: ({
        ready: "Installed", missing: "Not installed", waiting: "Waiting", failed: "Failed",
        installing: progress >= 0 ? "Installing " + Math.floor(progress * 100) + "%" : "Installing…"
    })[state_] || ""
    implicitHeight: column.implicitHeight + 19

    Accessible.role: Accessible.ListItem
    Accessible.name: [item.name, kind, sizeText, stateText].filter(Boolean).join(", ")
    Accessible.description: [item.purpose, item.detail].filter(Boolean).join(" ")

    Item {
        id: glyph
        objectName: "glyph-" + row.state_
        x: 12
        y: column.y + Math.round((name.height - height) / 2)
        width: 16
        height: 16

        Shape {
            anchors.fill: parent
            visible: row.state_ !== "installing"
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: 1.4
                strokeColor: row.failed ? "#ff8a80" : (row.state_ === "ready" ? "#f2f2f4" : "#59ffffff")
                fillColor: "transparent"
                PathAngleArc { centerX: 8; centerY: 8; radiusX: 7; radiusY: 7; startAngle: 0; sweepAngle: 360 }
            }
            ShapePath {
                strokeWidth: 1.6
                strokeColor: row.failed ? "#ff8a80" : (row.state_ === "ready" ? "#f2f2f4"
                    : (row.state_ === "waiting" ? "#8cffffff" : "transparent"))
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                PathSvg {
                    // A tick, an exclamation mark, or the hands of a clock.
                    path: row.failed ? "M 8 4.5 L 8 8.8 M 8 11.4 L 8 11.5"
                        : (row.state_ === "waiting" ? "M 8 4.8 L 8 8 L 10.4 9.4" : "M 4.8 8.2 L 7 10.4 L 11.2 5.8")
                }
            }
        }
        Shape {
            anchors.fill: parent
            visible: row.installing
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: 1.6
                strokeColor: "#f2f2f4"
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                PathAngleArc { centerX: 8; centerY: 8; radiusX: 7; radiusY: 7; startAngle: 0; sweepAngle: 270 }
            }
            RotationAnimation on rotation {
                running: row.installing && glyph.Window.visibility !== Window.Hidden
                from: 0; to: 360; duration: 900; loops: Animation.Infinite
            }
        }
    }

    Column {
        id: column
        x: 38
        y: 9
        width: row.width - x - 12
        spacing: 2

        Item {
            width: parent.width
            height: Math.max(name.height, size.height)
            SetupLabel {
                id: name
                objectName: "itemName"
                width: parent.width - size.width - 8
                text: row.item.name || ""
                font.pixelSize: Math.round(13 * row.scaling)
                font.weight: Font.Medium
            }
            SetupLabel {
                id: size
                objectName: "itemSize"
                anchors.right: parent.right
                text: row.sizeText
                color: "#8cffffff"
                font.pixelSize: Math.round(12 * row.scaling)
                font.features: ({ "tnum": 1 })
            }
        }
        SetupLabel {
            objectName: "itemPurpose"
            width: parent.width
            text: row.item.purpose || ""
            color: "#8cffffff"
            font.pixelSize: Math.round(12 * row.scaling)
        }
        SetupLabel {
            objectName: "itemState"
            width: parent.width
            text: row.stateText + " · " + row.kind
            color: row.failed ? "#ff8a80" : "#73ffffff"
            font.pixelSize: Math.round(11 * row.scaling)
            font.features: ({ "tnum": 1 })
        }
        SetupLabel {
            objectName: "itemDetail"
            width: parent.width
            visible: text !== ""
            text: row.item.detail || ""
            color: row.failed ? "#ff8a80" : "#73ffffff"
            font.pixelSize: Math.round(11 * row.scaling)
        }
    }

    // In the card's bottom margin, so that nothing moves when an install starts.
    T.ProgressBar {
        id: bar
        objectName: "itemProgress"
        anchors { left: column.left; right: parent.right; rightMargin: 12; bottom: parent.bottom; bottomMargin: 4 }
        height: 3
        visible: row.installing
        from: 0
        to: 100
        value: Math.max(0, row.progress) * 100
        indeterminate: row.progress < 0
        Accessible.name: (row.item.name || "") + " progress"
        background: Rectangle { radius: 1.5; color: "#1fffffff" }
        contentItem: Item {
            clip: true
            Rectangle {
                id: fill
                objectName: "progressFill"
                height: parent.height
                radius: 1.5
                color: "#f2f2f4"
                width: parent.width * (bar.indeterminate ? 0.3 : bar.position)
                SequentialAnimation on x {
                    running: bar.visible && bar.indeterminate
                    loops: Animation.Infinite
                    onStopped: fill.x = 0
                    NumberAnimation { from: -fill.width; to: bar.width; duration: 1100 }
                }
            }
        }
    }
}
