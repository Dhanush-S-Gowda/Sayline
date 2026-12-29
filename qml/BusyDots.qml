import QtQuick

// A calm indeterminate wave of three dots.
Item {
    id: dots
    property bool running: false
    property real phase: 0

    implicitWidth: 18
    implicitHeight: 18

    Timer {
        interval: 50
        repeat: true
        running: dots.running && dots.visible
        onTriggered: dots.phase = (dots.phase + 0.3) % (2 * Math.PI)
    }

    Repeater {
        model: 3
        Rectangle {
            required property int index
            x: index * 7
            y: (dots.height - height) / 2
            width: 4; height: 4; radius: 2
            color: "white"
            opacity: 0.25 + 0.6 * Math.pow(0.5 + 0.5 * Math.sin(dots.phase - index * 1.1), 2)
        }
    }
}
