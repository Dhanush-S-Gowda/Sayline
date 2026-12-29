import QtQuick
import QtQuick.Templates as T

// A small round stop button for the header. Never takes focus.
T.AbstractButton {
    id: button
    implicitWidth: 24
    implicitHeight: 24
    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    Accessible.name: "Stop dictation"

    background: Rectangle {
        radius: height / 2
        color: button.down ? "#73ff453a" : (button.hovered ? "#52ff453a" : "#33ff453a")
        antialiasing: true
    }
    contentItem: Item {
        Rectangle {
            anchors.centerIn: parent
            width: 8; height: 8; radius: 2
            color: "#ff5f57"
        }
    }
}
