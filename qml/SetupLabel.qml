import QtQuick

// Text on the setup page: plain, wrapped, in the app's font.
Text {
    textFormat: Text.PlainText
    wrapMode: Text.Wrap
    color: "#f2f2f4"
    font.family: Qt.application.font.family
    font.pixelSize: 13
}
