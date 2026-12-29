import QtQuick

// Five rounded bars following the microphone. Fast attack, slow release.
Item {
    id: wave
    property real level: 0
    property bool active: false
    property real smoothed: 0
    property real phase: 0
    readonly property var weights: [0.55, 0.85, 1.0, 0.75, 0.5]

    implicitWidth: 23
    implicitHeight: 18

    function step() {
        // Speech levels sit low, so lift the quiet end.
        const goal = active ? Math.sqrt(Math.max(0, Math.min(1, level))) : 0
        smoothed += (goal - smoothed) * (goal > smoothed ? 0.45 : 0.16)
        if (smoothed < 0.005 && goal === 0)
            smoothed = 0
        phase += 0.36
    }

    Timer {
        interval: 33
        repeat: true
        running: wave.visible && (wave.smoothed > 0 || (wave.active && wave.level > 0.001))
        onTriggered: wave.step()
    }

    Repeater {
        model: 5
        Rectangle {
            required property int index
            x: index * 5
            width: 3
            radius: 1.5
            height: 3 + wave.smoothed * 15 * wave.weights[index]
                    * (0.72 + 0.28 * Math.sin(wave.phase + index * 1.9))
            y: (wave.height - height) / 2
            color: "#f2f2f4"
            antialiasing: true
        }
    }
}
