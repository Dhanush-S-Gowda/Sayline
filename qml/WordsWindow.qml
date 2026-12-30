import QtQuick
import QtQuick.Window
import QtQuick.Shapes
import QtQuick.Templates as T

// The user's words, edited in the app. An ordinary window that takes the keyboard;
// packaging/focus.js knows it by its title and never pastes into it.
Window {
    id: root
    objectName: "wordsWindow"
    title: "Sayline words"
    width: 420
    height: 520
    minimumWidth: 340
    minimumHeight: 360
    color: "#0b0b0d"
    visible: false

    property var rows: []           // words.entries, replaced only when they differ
    property int selected: -1       // the row the keyboard is on
    property int editing: -1
    property string draftWord: ""
    property string draftHeard: ""
    property string removed: ""     // what Undo would bring back
    property string problem: ""
    readonly property int sidePadding: 18

    function open() {
        words.reload()
        refresh()
        editing = -1
        removed = ""
        problem = words.error
        if (!visible || visibility === Window.Minimized)
            showNormal()
        raise()
        requestActivate()
        wordField.forceActiveFocus()
    }
    function refresh() {
        const next = words.entries
        if (JSON.stringify(next) === JSON.stringify(rows))
            return
        const scrolled = list.contentY - list.originY
        editing = -1
        rows = next
        selected = Math.min(selected, rows.length - 1)
        list.forceLayout()
        list.contentY = list.originY + Math.max(0, Math.min(scrolled, list.contentHeight - list.height))
    }
    function add() {
        const ok = words.add(wordField.text, heardField.text)
        problem = ok ? "" : words.error
        if (ok) {
            removed = ""
            wordField.clear()
            heardField.clear()
            list.positionViewAtEnd()
        }
        wordField.forceActiveFocus()
    }
    // False: the row stays open, with the reason shown.
    function save() {
        if (editing < 0)
            return true
        const index = editing
        if (!words.update(index, draftWord, draftHeard)) {
            problem = words.error
            return false
        }
        editing = -1
        removed = ""
        problem = ""
        list.forceActiveFocus()
        return true
    }
    function edit(index) {
        if (index === editing || !save() || index >= rows.length)
            return
        selected = index
        draftWord = rows[index].word
        draftHeard = rows[index].heard
        editing = index
        list.positionViewAtIndex(index, ListView.Contain)
    }
    function cancel() {
        editing = -1
        problem = ""
        list.forceActiveFocus()
    }
    function remove(index) {
        const word = rows[index].word
        editing = -1
        const ok = words.remove(index)
        problem = ok ? "" : words.error
        if (ok)
            removed = word
    }
    function undo() {
        const ok = words.undo()
        problem = ok ? "" : words.error
        removed = ""
        list.forceActiveFocus()
    }

    Connections {
        target: words
        function onChanged() { root.refresh() }
    }
    Component.onCompleted: refresh()
    Shortcut {
        sequences: ["Escape"]
        onActivated: root.editing >= 0 ? root.cancel() : root.close()
    }

    component Label: Text {
        textFormat: Text.PlainText
        color: "#f2f2f4"
        font.family: Qt.application.font.family
        font.pixelSize: 13
        elide: Text.ElideRight
    }

    Label {
        id: heading
        x: root.sidePadding
        y: 16
        text: "Your words"
        font.pixelSize: 16
        font.weight: Font.DemiBold
    }
    Label {
        objectName: "countText"
        anchors.right: parent.right
        anchors.rightMargin: root.sidePadding
        anchors.baseline: heading.baseline
        text: root.rows.length + " of " + words.limit
        color: "#73ffffff"
        font.features: ({ "tnum": 1 })
    }

    Column {
        id: entry
        x: root.sidePadding
        y: heading.y + heading.height + 14
        width: root.width - 2 * root.sidePadding
        spacing: 8

        WordField {
            id: wordField
            objectName: "wordField"
            width: parent.width
            placeholderText: "Word or name"
            focus: true
            onTextEdited: root.problem = ""
            onAccepted: root.add()
        }
        Item {
            width: parent.width
            height: addButton.height
            WordField {
                id: heardField
                objectName: "heardField"
                width: parent.width - addButton.width - 8
                placeholderText: "Heard as (optional)"
                onTextEdited: root.problem = ""
                onAccepted: root.add()
            }
            TextButton {
                id: addButton
                objectName: "addButton"
                anchors.right: parent.right
                text: "Add"
                onClicked: root.add()
            }
        }
        Label {
            objectName: "errorText"
            width: parent.width
            visible: text !== ""
            text: root.problem
            wrapMode: Text.Wrap
            color: "#ff8a80"
            Accessible.role: Accessible.AlertMessage
            Accessible.name: text
        }
    }

    ListView {
        id: list
        objectName: "wordList"
        anchors {
            left: parent.left; right: parent.right; top: entry.bottom; bottom: undoLine.top
            leftMargin: 8; rightMargin: 8; topMargin: 12; bottomMargin: 8
        }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.rows.length
        activeFocusOnTab: root.rows.length > 0
        keyNavigationEnabled: false
        Accessible.role: Accessible.List
        Accessible.name: "Your words"
        onActiveFocusChanged: if (activeFocus && root.selected < 0 && root.rows.length) root.selected = 0

        function step(by) {
            root.selected = Math.max(0, Math.min(root.rows.length - 1, root.selected + by))
            positionViewAtIndex(root.selected, ListView.Contain)
        }
        Keys.onUpPressed: step(-1)
        Keys.onDownPressed: step(1)
        Keys.onReturnPressed: if (root.selected >= 0) root.edit(root.selected)
        Keys.onEnterPressed: if (root.selected >= 0) root.edit(root.selected)
        Keys.onDeletePressed: if (root.selected >= 0 && root.editing < 0) root.remove(root.selected)

        T.ScrollBar.vertical: T.ScrollBar {
            id: scroll
            implicitWidth: 6
            visible: size < 1
            contentItem: Rectangle {
                implicitWidth: 4
                radius: 2
                color: scroll.pressed ? "#73ffffff" : "#40ffffff"
            }
        }

        delegate: Item {
            id: row
            objectName: "wordRow"
            required property int index
            readonly property var item: root.rows[index] || ({ word: "", heard: "" })
            readonly property bool open: root.editing === index
            width: list.width
            height: open ? 88 : (item.heard !== "" ? 48 : 36)

            Accessible.role: Accessible.ListItem
            Accessible.name: item.heard !== "" ? item.word + ", heard as " + item.heard : item.word
            Accessible.onPressAction: root.edit(index)

            // The row the editor opens in takes the keyboard.
            // A closed editor lets go of it, so that the list has the keys again.
            function takeFocus() {
                if (open)
                    Qt.callLater(editWord.forceActiveFocus)
                else
                    editWord.focus = editHeard.focus = false
            }
            onOpenChanged: takeFocus()
            Component.onCompleted: takeFocus()

            Rectangle {
                anchors { fill: parent; topMargin: 1; bottomMargin: 1 }
                radius: 10
                color: row.open ? "#141416" : (hover.hovered ? "#17171a" : "transparent")
                border.color: list.activeFocus && root.selected === row.index && !row.open
                    ? "#66ffffff" : "transparent"
            }
            HoverHandler { id: hover }
            TapHandler {
                enabled: !row.open
                onTapped: root.edit(row.index)
            }

            Column {
                visible: !row.open
                x: 10
                width: parent.width - 52
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Label {
                    objectName: "rowWord"
                    width: parent.width
                    text: row.item.word
                }
                Label {
                    objectName: "rowHeard"
                    width: parent.width
                    visible: row.item.heard !== ""
                    text: "heard as " + row.item.heard
                    color: "#73ffffff"
                    font.pixelSize: 11
                }
            }
            T.AbstractButton {
                id: removeButton
                objectName: "removeButton"
                visible: !row.open
                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                width: 24
                height: 24
                focusPolicy: Qt.NoFocus
                hoverEnabled: true
                Accessible.name: "Remove " + row.item.word
                onClicked: root.remove(row.index)
                readonly property color ink: down || hovered ? "#f2f2f4" : "#59ffffff"
                background: Rectangle {
                    radius: height / 2
                    color: removeButton.down ? "#33ffffff" : (removeButton.hovered ? "#1fffffff" : "transparent")
                }
                contentItem: Item {
                    Shape {
                        anchors.centerIn: parent
                        width: 8
                        height: 8
                        preferredRendererType: Shape.CurveRenderer
                        ShapePath {
                            strokeColor: removeButton.ink
                            strokeWidth: 1.3
                            fillColor: "transparent"
                            capStyle: ShapePath.RoundCap
                            PathSvg { path: "M 0.5 0.5 L 7.5 7.5 M 7.5 0.5 L 0.5 7.5" }
                        }
                    }
                }
            }

            Column {
                visible: row.open
                x: 8
                width: parent.width - 16
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8
                // Enter saves; it must not travel on to the list and open the row again.
                Keys.onReturnPressed: {}
                Keys.onEnterPressed: {}
                WordField {
                    id: editWord
                    objectName: "editWord"
                    width: parent.width
                    placeholderText: "Word or name"
                    text: row.open ? root.draftWord : ""
                    onTextEdited: { root.draftWord = text; root.problem = "" }
                    onAccepted: root.save()
                }
                Item {
                    width: parent.width
                    height: saveButton.height
                    WordField {
                        id: editHeard
                        objectName: "editHeard"
                        width: parent.width - saveButton.width - 8
                        placeholderText: "Heard as (optional)"
                        text: row.open ? root.draftHeard : ""
                        onTextEdited: { root.draftHeard = text; root.problem = "" }
                        onAccepted: root.save()
                    }
                    TextButton {
                        id: saveButton
                        objectName: "saveButton"
                        anchors.right: parent.right
                        text: "Save"
                        onClicked: root.save()
                    }
                }
            }
        }
    }

    Column {
        objectName: "emptyState"
        visible: root.rows.length === 0
        anchors.centerIn: list
        width: list.width - 48
        spacing: 6
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: "No words yet"
            font.weight: Font.Medium
        }
        Label {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: "Add a name or term Sayline should spell your way. If it keeps coming out wrong, add what is heard too."
            color: "#73ffffff"
        }
    }

    Item {
        id: undoLine
        anchors {
            left: parent.left; right: parent.right; bottom: parent.bottom
            leftMargin: root.sidePadding; rightMargin: root.sidePadding
        }
        height: root.removed !== "" ? 50 : 0
        visible: height > 0
        Label {
            objectName: "removedText"
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - undoButton.width - 10
            text: "Removed " + root.removed
            color: "#8cffffff"
        }
        TextButton {
            id: undoButton
            objectName: "undoButton"
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            implicitHeight: 30
            text: "Undo"
            onClicked: root.undo()
        }
    }
}
