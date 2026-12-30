import QtQuick
import QtQuick.Templates as T

// A rounded button with one label on it.
T.AbstractButton {
    id: button
    property bool primary: false    // the one button a page is about
    property int textSize: 13
    implicitWidth: label.implicitWidth + 28
    implicitHeight: Math.max(34, label.implicitHeight + 14)
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.name: text
    // A held key presses once.
    Keys.onReturnPressed: (event) => { if (!event.isAutoRepeat) clicked() }
    Keys.onEnterPressed: (event) => { if (!event.isAutoRepeat) clicked() }

    background: Rectangle {
        radius: 10
        color: button.primary ? (button.down ? "#b8b8bd" : (button.hovered ? "#ffffff" : "#e8e8ec"))
            : (button.down ? "#3dffffff" : (button.hovered ? "#2bffffff" : "#1fffffff"))
        border.color: !button.visualFocus ? "transparent" : (button.primary ? "#0b0b0d" : "#99ffffff")
        // On the light button the ring goes around the outside.
        Rectangle {
            visible: button.primary && button.visualFocus
            anchors { fill: parent; margins: -3 }
            radius: 13
            color: "transparent"
            border { color: "#f2f2f4"; width: 1.5 }
        }
    }
    contentItem: Text {
        id: label
        text: button.text
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: button.primary ? "#0b0b0d" : "#f2f2f4"
        font.family: Qt.application.font.family
        font.pixelSize: button.textSize
        font.weight: Font.Medium
    }
}
