import QtQuick
import QtQuick.Templates as T

// A rounded button with one word on it.
T.AbstractButton {
    id: button
    implicitWidth: label.implicitWidth + 28
    implicitHeight: 34
    focusPolicy: Qt.StrongFocus
    hoverEnabled: true
    Accessible.name: text
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()

    background: Rectangle {
        radius: 10
        color: button.down ? "#3dffffff" : (button.hovered ? "#2bffffff" : "#1fffffff")
        border.color: button.visualFocus ? "#99ffffff" : "transparent"
    }
    contentItem: Text {
        id: label
        text: button.text
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: "#f2f2f4"
        font.family: Qt.application.font.family
        font.pixelSize: 13
        font.weight: Font.Medium
    }
}
