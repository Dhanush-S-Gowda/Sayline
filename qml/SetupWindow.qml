import QtQuick
import QtQuick.Window
import QtQuick.Templates as T

// The first thing a new user sees, and the settings afterwards. An ordinary window on one page.
Window {
    id: root
    objectName: "setupWindow"
    title: "Sayline setup"
    width: 480
    height: 640
    minimumWidth: 380
    minimumHeight: 440
    color: "#0b0b0d"
    visible: false

    readonly property var items: setup.items
    readonly property bool failed: items.some(item => item.state === "failed")
    property string platform: Qt.platform.os
    property bool recording: false
    onRecordingChanged: setup.recording = recording
    property string held: ""        // the modifiers down while recording
    property string unusable: ""    // a key that has no name
    readonly property int sidePadding: 18
    // Larger system fonts make the whole page larger.
    readonly property real scaling: Math.max(1, metrics.height / 18)

    FontMetrics { id: metrics; font: Qt.application.font }
    function px(size) { return Math.round(size * scaling) }

    function open() {
        setup.refresh()
        stopRecording()
        if (!visible || visibility === Window.Minimized) {
            showNormal()
            page.contentY = 0
        }
        raise()
        requestActivate()
        mainButton.forceActiveFocus(Qt.TabFocusReason)
    }

    // --- sizes ---
    // In bytes; 0 for nothing to download, NaN for unknown.
    function bytes(size) {
        if (!size)
            return 0
        if (typeof size === "number")
            return size
        const found = /([\d.]+)\s*([KMG])i?B/i.exec(size)
        return found ? Number(found[1]) * ({ K: 1e3, M: 1e6, G: 1e9 })[found[2].toUpperCase()] : NaN
    }
    function formatted(n) {
        if (n >= 1e9)
            return (n / 1e9).toFixed(1) + " GB"
        return n >= 1e6 ? Math.round(n / 1e6) + " MB" : Math.max(1, Math.round(n / 1e3)) + " KB"
    }
    function sizeText(size) { return typeof size === "number" ? (size > 0 ? formatted(size) : "") : size || "" }
    readonly property real toDownload: items.filter(item => item.state !== "ready")
        .reduce((sum, item) => sum + bytes(item.size), 0)

    // --- the shortcut ---
    // Portable text calls Command "Ctrl" and the Control key "Meta" on macOS.
    function keyNames(portable) {
        const names = platform === "osx" ? { Ctrl: "⌘", Meta: "⌃", Alt: "⌥", Shift: "⇧" }
            : (platform === "windows" ? { Meta: "Win" } : {})
        return portable === "" ? [] : portable.split(/\+(?!$)/).map(part => names[part] || part)
    }
    readonly property string shortcutText: keyNames(setup.shortcut).join(platform === "osx" ? "" : "+")

    function modifierOf(key) {
        switch (key) {
        case Qt.Key_Control: return Qt.ControlModifier
        case Qt.Key_Shift: return Qt.ShiftModifier
        case Qt.Key_Alt: return Qt.AltModifier
        case Qt.Key_Meta: case Qt.Key_Super_L: case Qt.Key_Super_R: return Qt.MetaModifier
        }
        return 0
    }
    function modifierText(modifiers) {
        return (modifiers & Qt.MetaModifier ? "Meta+" : "") + (modifiers & Qt.ControlModifier ? "Ctrl+" : "")
            + (modifiers & Qt.AltModifier ? "Alt+" : "") + (modifiers & Qt.ShiftModifier ? "Shift+" : "")
    }
    function keyName(key) {
        if (key > 0x20 && key < 0x7f)
            return String.fromCharCode(key)
        if (key >= Qt.Key_F1 && key <= Qt.Key_F35)
            return "F" + (key - Qt.Key_F1 + 1)
        const names = new Map([
            [Qt.Key_Space, "Space"], [Qt.Key_Escape, "Esc"], [Qt.Key_Tab, "Tab"], [Qt.Key_Backtab, "Tab"], [Qt.Key_Return, "Return"],
            [Qt.Key_Enter, "Enter"], [Qt.Key_Backspace, "Backspace"], [Qt.Key_Delete, "Del"],
            [Qt.Key_Insert, "Ins"], [Qt.Key_Home, "Home"], [Qt.Key_End, "End"], [Qt.Key_PageUp, "PgUp"],
            [Qt.Key_PageDown, "PgDown"], [Qt.Key_Left, "Left"], [Qt.Key_Right, "Right"], [Qt.Key_Up, "Up"],
            [Qt.Key_Down, "Down"], [Qt.Key_Print, "Print"], [Qt.Key_Pause, "Pause"],
            [Qt.Key_ScrollLock, "ScrollLock"], [Qt.Key_Menu, "Menu"]])
        return names.get(key) || ""
    }
    function record() {
        held = unusable = ""
        recording = true
        recorder.forceActiveFocus(Qt.TabFocusReason)
    }
    function stopRecording() {
        if (!recording)
            return
        recording = false
        held = unusable = ""
        if (recorder.activeFocus)
            changeButton.forceActiveFocus(Qt.TabFocusReason)
    }
    function pressed(event) {
        const modifiers = event.modifiers & (Qt.MetaModifier | Qt.ControlModifier | Qt.AltModifier | Qt.ShiftModifier)
        const own = modifierOf(event.key)
        const plain = !(modifiers & (Qt.MetaModifier | Qt.ControlModifier | Qt.AltModifier))
        // Tab leaves the field, as everywhere else.
        if (plain && (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab)) {
            stopRecording()
            event.accepted = false
            return
        }
        event.accepted = true
        if (event.isAutoRepeat)
            return
        unusable = ""
        if (event.key === Qt.Key_Escape && !modifiers) {
            stopRecording()
        } else if (own) {
            held = modifierText(modifiers | own)
        } else {
            const name = keyName(event.key)
            if (name === "")
                unusable = "That key cannot be used."
            else if (setup.setShortcut(modifierText(modifiers) + name))
                stopRecording()
            else
                held = ""
        }
    }

    Connections {
        target: setup
        // A button that goes away must not take the keyboard with it.
        function onChanged() {
            if (!doneButton.visible && root.activeFocusItem === doneButton)
                mainButton.forceActiveFocus(Qt.TabFocusReason)
        }
    }
    onActiveChanged: if (!active) stopRecording()
    // Keep what has the keyboard in view.
    onActiveFocusItemChanged: {
        let item = activeFocusItem
        while (item && item !== page.contentItem)
            item = item.parent
        if (!item)
            return
        const top = activeFocusItem.mapToItem(page.contentItem, 0, 0).y
        const bottom = top + activeFocusItem.height
        if (top - 8 < page.contentY)
            page.contentY = Math.max(0, top - 8)
        else if (bottom + 8 > page.contentY + page.height)
            page.contentY = bottom + 8 - page.height
    }
    Shortcut {
        sequences: ["Escape"]
        enabled: !root.recording
        onActivated: root.close()
    }

    component Heading: SetupLabel {
        font.pixelSize: root.px(14)
        font.weight: Font.DemiBold
        Accessible.role: Accessible.Heading
        Accessible.name: text
    }
    component Note: SetupLabel {
        color: "#8cffffff"
        font.pixelSize: root.px(12)
    }
    component Button: TextButton { textSize: root.px(13) }

    Item {
        anchors.fill: parent
        function scroll(by) {
            page.contentY = Math.max(0, Math.min(page.contentHeight - page.height, page.contentY + by))
        }
        Keys.onUpPressed: scroll(-40)
        Keys.onDownPressed: scroll(40)
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown) {
                scroll((event.key === Qt.Key_PageUp ? -0.8 : 0.8) * page.height)
                event.accepted = true
            }
        }

        Flickable {
            id: page
            objectName: "setupPage"
            anchors { left: parent.left; right: parent.right; top: parent.top; bottom: footer.top }
            clip: true
            contentWidth: width
            contentHeight: content.implicitHeight + 24
            boundsBehavior: Flickable.StopAtBounds

            T.ScrollBar.vertical: T.ScrollBar {
                id: bar
                implicitWidth: 8
                padding: 2
                visible: size < 1
                contentItem: Rectangle {
                    implicitWidth: 4
                    radius: 2
                    color: bar.pressed ? "#73ffffff" : "#40ffffff"
                }
            }

            Column {
                id: content
                x: root.sidePadding
                y: 16
                width: page.width - 2 * root.sidePadding
                spacing: 8

                Heading {
                    objectName: "headingText"
                    width: parent.width
                    text: setup.ready ? "Sayline" : "Set up Sayline"
                    font.pixelSize: root.px(18)
                }
                // Room for the longer of the two, so the list below never moves.
                Item {
                    width: parent.width
                    height: Math.max(intro.implicitHeight, readyText.implicitHeight)
                    Note {
                        id: intro
                        objectName: "introText"
                        width: parent.width
                        visible: !setup.ready
                        font.pixelSize: root.px(13)
                        text: "Sayline types what you say. Your speech stays on this computer; only the downloads need the internet."
                    }
                    Note {
                        id: readyText
                        objectName: "readyText"
                        width: parent.width
                        visible: setup.ready
                        font.pixelSize: root.px(13)
                        color: "#f2f2f4"
                        text: "Ready. Press " + (root.shortcutText || "your shortcut") + " and speak."
                    }
                }

                Column {
                    width: parent.width
                    topPadding: 4
                    spacing: 6
                    Accessible.role: Accessible.List
                    Accessible.name: "What Sayline needs"
                    Repeater {
                        model: root.items.length
                        Rectangle {
                            required property int index
                            width: parent.width
                            height: entry.implicitHeight
                            radius: 10
                            color: "#141416"
                            SetupItem {
                                id: entry
                                width: parent.width
                                item: root.items[parent.index] || ({})
                                scaling: root.scaling
                                sizeText: root.sizeText(item.size)
                            }
                        }
                    }
                }

                Heading { width: parent.width; topPadding: 10; text: "Shortcut" }
                Item {
                    width: parent.width
                    height: Math.max(keys.height, recorder.height, changeButton.height)
                    Flow {
                        id: keys
                        objectName: "shortcutKeys"
                        visible: !root.recording
                        width: parent.width - (changeButton.visible ? changeButton.width + 8 : 0)
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        Accessible.role: Accessible.StaticText
                        Accessible.name: "Shortcut: " + root.shortcutText
                        Repeater {
                            model: root.keyNames(setup.shortcut)
                            Rectangle {
                                required property string modelData
                                width: Math.max(height, cap.implicitWidth + 16)
                                height: cap.implicitHeight + 10
                                radius: 7
                                color: "#17171a"
                                border.color: "#1fffffff"
                                SetupLabel {
                                    id: cap
                                    objectName: "keyCap"
                                    anchors.centerIn: parent
                                    text: parent.modelData
                                    font.pixelSize: root.px(13)
                                    Accessible.ignored: true
                                }
                            }
                        }
                    }
                    Rectangle {
                        id: recorder
                        objectName: "recorder"
                        visible: root.recording
                        width: parent.width - changeButton.width - 8
                        height: Math.max(34, recorderText.implicitHeight + 14)
                        anchors.verticalCenter: parent.verticalCenter
                        radius: 10
                        color: "#17171a"
                        border.color: "#99ffffff"
                        Accessible.role: Accessible.EditableText
                        Accessible.name: "New shortcut"
                        Accessible.description: recorderText.text
                        // Every key belongs to the recording, Escape and Tab included.
                        Keys.onShortcutOverride: (event) => event.accepted = true
                        Keys.onPressed: (event) => root.pressed(event)
                        Keys.onReleased: (event) => {
                            const own = root.modifierOf(event.key)
                            if (own)
                                root.held = root.modifierText(event.modifiers & ~own)
                            event.accepted = true
                        }
                        onActiveFocusChanged: if (!activeFocus) root.stopRecording()
                        SetupLabel {
                            id: recorderText
                            objectName: "recorderText"
                            x: 12
                            width: parent.width - 24
                            anchors.verticalCenter: parent.verticalCenter
                            text: root.held !== "" ? root.keyNames(root.held.slice(0, -1)).join(" + ") + " + …"
                                : "Press the new keys (Esc cancels)"
                            color: root.held !== "" ? "#f2f2f4" : "#8cffffff"
                            font.pixelSize: root.px(13)
                        }
                    }
                    Button {
                        id: changeButton
                        objectName: "changeButton"
                        visible: setup.shortcutEditable
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                        text: root.recording ? "Cancel" : "Change"
                        // Clicking it must not first end the recording it is about to end.
                        focusPolicy: root.recording ? Qt.TabFocus : Qt.StrongFocus
                        Accessible.name: root.recording ? "Cancel changing the shortcut" : "Change the shortcut"
                        onClicked: root.recording ? root.stopRecording() : root.record()
                    }
                }
                Note {
                    objectName: "shortcutError"
                    width: parent.width
                    visible: text !== ""
                    text: root.unusable || setup.shortcutError
                    color: "#ff8a80"
                    Accessible.role: Accessible.AlertMessage
                    Accessible.name: text
                }
                Note {
                    objectName: "shortcutNote"
                    width: parent.width
                    visible: text !== ""
                    text: setup.shortcutNote
                }
                Button {
                    objectName: "settingsButton"
                    visible: !setup.shortcutEditable
                    text: "Open system settings"
                    onClicked: setup.openShortcutSettings()
                }

                Item {
                    width: parent.width
                    height: pasteSwitch.height + 10
                    T.Switch {
                        id: pasteSwitch
                        objectName: "pasteSwitch"
                        y: 10
                        width: parent.width
                        height: Math.max(28, pasteLabel.implicitHeight + 6)
                        hoverEnabled: true
                        focusPolicy: Qt.StrongFocus
                        text: "Paste into the app I was using"
                        checked: setup.paste
                        Accessible.name: text
                        Accessible.description: setup.pasteNote
                        Accessible.checkable: true
                        Accessible.checked: checked
                        onClicked: {
                            setup.paste = checked
                            checked = Qt.binding(() => setup.paste)
                        }
                        Keys.onReturnPressed: { toggle(); clicked() }
                        Keys.onEnterPressed: { toggle(); clicked() }
                        contentItem: SetupLabel {
                            id: pasteLabel
                            rightPadding: 48
                            verticalAlignment: Text.AlignVCenter
                            text: pasteSwitch.text
                            font.pixelSize: root.px(13)
                            font.weight: Font.Medium
                            Accessible.ignored: true
                        }
                        indicator: Rectangle {
                            x: pasteSwitch.width - width - 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: 36
                            height: 20
                            radius: 10
                            color: pasteSwitch.checked ? "#e8e8ec" : "#1fffffff"
                            Rectangle {
                                x: pasteSwitch.checked ? parent.width - width - 3 : 3
                                anchors.verticalCenter: parent.verticalCenter
                                width: 14
                                height: 14
                                radius: 7
                                color: pasteSwitch.checked ? "#0b0b0d" : "#b3ffffff"
                                Behavior on x { NumberAnimation { duration: 90 } }
                            }
                            Rectangle {
                                visible: pasteSwitch.visualFocus
                                anchors { fill: parent; margins: -3 }
                                radius: 13
                                color: "transparent"
                                border { color: "#f2f2f4"; width: 1.5 }
                            }
                        }
                    }
                }
                Note {
                    objectName: "pasteNote"
                    width: parent.width
                    visible: text !== ""
                    text: setup.pasteNote
                }

                Heading { width: parent.width; topPadding: 10; text: "Your words" }
                Note {
                    width: parent.width
                    text: "Teach Sayline names and terms, for example “Sayline” when it hears “saline”."
                }
                Button {
                    objectName: "wordsButton"
                    text: "Edit words"
                    onClicked: dictation.EditWords()
                }
            }
        }

        // Always in reach, and always the same height.
        Item {
            id: footer
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: closingNote.implicitHeight + mainButton.height + 30

            // Opaque: the software renderer lets shapes show through the page's clip.
            Rectangle { anchors.fill: parent; color: root.color }
            Rectangle { width: parent.width; height: 1; color: "#14ffffff" }
            Note {
                id: closingNote
                objectName: "closingNote"
                x: root.sidePadding
                y: 8
                width: parent.width - 2 * root.sidePadding
                opacity: setup.busy ? 1 : 0
                Accessible.ignored: !setup.busy
                horizontalAlignment: Text.AlignHCenter
                text: "You can close this window; installing goes on."
            }
            Button {
                id: mainButton
                objectName: "mainButton"
                x: root.sidePadding
                anchors { bottom: parent.bottom; bottomMargin: 14 }
                width: parent.width - 2 * root.sidePadding - (doneButton.visible ? doneButton.width + 8 : 0)
                implicitHeight: root.px(38)
                primary: !setup.busy
                readonly property string step: setup.busy ? "cancel" : (root.failed ? "retry"
                    : (setup.ready && setup.complete ? "done" : "install"))
                text: step === "cancel" ? "Cancel" : step === "retry" ? "Try again" : step === "done" ? "Done"
                    : (root.toDownload > 0 ? "Install · " + root.formatted(root.toDownload) : "Install")
                onClicked: {
                    if (step === "cancel")
                        setup.cancel()
                    else if (step === "done")
                        doneButton.clicked()
                    else
                        setup.install()
                }
            }
            // Only the optional part is left: finishing without it is fine.
            Button {
                id: doneButton
                objectName: "doneButton"
                visible: setup.ready && !setup.complete && !setup.busy
                anchors { right: parent.right; rightMargin: root.sidePadding; bottom: mainButton.bottom }
                width: Math.max(96, implicitWidth)
                height: mainButton.height
                text: "Done"
                onClicked: {
                    setup.finish()
                    root.close()
                }
            }
        }
    }
}
