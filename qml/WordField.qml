import QtQuick
import QtQuick.Templates as T

// A rounded text field with a placeholder, in the notch's colours.
T.TextField {
    id: field
    implicitWidth: 120
    implicitHeight: 34
    leftPadding: 12
    rightPadding: 12
    verticalAlignment: TextInput.AlignVCenter
    color: "#f2f2f4"
    selectionColor: "#4dffffff"
    selectedTextColor: "#ffffff"
    selectByMouse: true
    font.family: Qt.application.font.family
    font.pixelSize: 13
    Accessible.name: placeholderText

    background: Rectangle {
        radius: 10
        color: "#17171a"
        border.color: field.activeFocus ? "#66ffffff" : "#1fffffff"
    }
    Text {
        x: field.leftPadding
        width: field.width - field.leftPadding - field.rightPadding
        anchors.verticalCenter: parent.verticalCenter
        visible: field.text === "" && field.preeditText === ""
        text: field.placeholderText
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: "#66ffffff"
        font: field.font
    }
}
