import QtQuick

// The dim "heard" line and the main text. Laid out once at the open width;
// the parent clips it to the black shape.
Item {
    id: view

    property string heard: ""
    property string formatted: ""
    property string pending: ""
    property real maximumTextHeight: 300

    readonly property int heardHeight: 24
    readonly property real textHeight: finalText.implicitHeight
    readonly property real visibleTextHeight: Math.min(textHeight, maximumTextHeight)
    readonly property real maximumScroll: Math.max(0, textHeight - maximumTextHeight)
    property bool following: true    // false while the user is reading further up
    property bool smoothScroll: true

    implicitHeight: heardHeight + visibleTextHeight

    // A move made by the user. Following resumes once they are back at the bottom.
    function scrollTo(position, animated) {
        const to = Math.max(0, Math.min(maximumScroll, position))
        following = to >= maximumScroll - 2
        glide(to, animated ? 140 : 0)
    }
    function scrollBy(delta, animated) {
        scrollTo((motion.running ? motion.to : viewport.contentY) + delta, animated)
    }
    function glide(to, duration) {
        motion.stop()
        if (duration > 0 && smoothScroll) {
            motion.from = viewport.contentY
            motion.to = to
            motion.duration = duration
            motion.start()
        } else {
            viewport.contentY = to
        }
    }
    function reset() {
        following = true
        glide(maximumScroll, 0)
    }
    onMaximumScrollChanged: {
        if (following)
            glide(maximumScroll, 220)
        else {
            if (viewport.contentY > maximumScroll)
                glide(maximumScroll, 0)
            Qt.callLater(resumeAtBottom)   // once the whole update is in
        }
    }
    // Shorter text can leave the user at the bottom without them moving.
    function resumeAtBottom() {
        if (!following && (motion.running ? motion.to : viewport.contentY) >= maximumScroll - 2) {
            following = true
            glide(maximumScroll, 0)
        }
    }

    NumberAnimation {
        id: motion
        target: viewport
        property: "contentY"
        easing.type: Easing.OutCubic
    }

    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        margin: 20
        onWheel: function(event) {
            if (event.pixelDelta.y !== 0)
                view.scrollBy(-event.pixelDelta.y, false)
            else
                view.scrollBy(-event.angleDelta.y / 2, true)
        }
    }

    // Transcript text is untrusted: everything is escaped before StyledText sees it.
    function escaped(text) {
        return text.replace(/\r\n|\r|\u2028|\u2029/g, "\n")
            .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
            .replace(/"/g, "&quot;").replace(/'/g, "&apos;")
            .replace(/\t/g, "    ")
            .replace(/ (?= )/g, "&nbsp;")
            .replace(/\n/g, "<br>")
    }
    readonly property string separator: formatted !== "" && pending !== ""
                                        && !/\s$/.test(formatted) && !/^\s/.test(pending) ? " " : ""

    Text {
        objectName: "heardText"
        width: view.width
        height: 18
        // Only the tail can be seen, so only the tail is laid out.
        text: view.heard.slice(-240).replace(/\s+/g, " ")
        textFormat: Text.PlainText
        elide: Text.ElideLeft
        maximumLineCount: 1
        verticalAlignment: Text.AlignVCenter
        color: "#66ffffff"
        font.family: Qt.application.font.family
        font.pixelSize: 12
    }

    Flickable {
        id: viewport
        objectName: "transcriptView"
        y: view.heardHeight
        width: view.width
        height: view.visibleTextHeight
        contentWidth: width
        contentHeight: view.textHeight
        clip: true
        interactive: false      // wheel and scroll bar go through scrollTo()

        Text {
            id: finalText
            objectName: "finalText"
            readonly property string plainText: view.formatted + view.separator + view.pending
            width: viewport.width
            text: view.escaped(view.formatted) + view.separator
                  + (view.pending === "" ? "" : "<font color=\"#73ffffff\">" + view.escaped(view.pending) + "</font>")
            textFormat: Text.StyledText
            wrapMode: Text.Wrap
            // 1.4 x the font size, as CSS counts it; the font's own spacing is wider.
            lineHeightMode: Text.FixedHeight
            lineHeight: 24
            color: "#f5f5f7"
            font.family: Qt.application.font.family
            font.pixelSize: 17
            Accessible.name: plainText
        }
    }

    // Hidden lines dissolve into the shape instead of being sliced.
    Rectangle {
        y: viewport.y
        width: viewport.width
        height: 28
        opacity: Math.max(0, Math.min(1, viewport.contentY / 16))
        visible: opacity > 0
        gradient: Gradient {
            GradientStop { position: 0; color: "#ff050506" }
            GradientStop { position: 0.2; color: "#ff050506" }
            GradientStop { position: 1; color: "#00050506" }
        }
    }
    Rectangle {
        y: viewport.y + viewport.height - height
        width: viewport.width
        height: 22
        opacity: view.following ? 0
                 : Math.max(0, Math.min(1, (view.maximumScroll - viewport.contentY) / 16))
        visible: opacity > 0
        gradient: Gradient {
            GradientStop { position: 0; color: "#00050506" }
            GradientStop { position: 1; color: "#ff050506" }
        }
    }

    // Sits in the panel's right padding, so the text never reflows for it.
    Item {
        id: scrollBar
        objectName: "scrollBar"
        x: view.width + 5
        y: viewport.y
        width: 14
        height: viewport.height - 6      // stays clear of the rounded corner
        visible: view.maximumScroll > 0.5

        readonly property real thumbHeight: Math.max(28, height * height / Math.max(1, view.textHeight))
        readonly property real travel: Math.max(1, height - thumbHeight)
        readonly property bool active: grip.containsMouse || grip.pressed

        Rectangle {
            id: thumb
            x: (parent.width - width) / 2
            y: scrollBar.travel * Math.max(0, Math.min(1, viewport.contentY / Math.max(1, view.maximumScroll)))
            width: scrollBar.active ? 7 : 4
            height: scrollBar.thumbHeight
            radius: width / 2
            color: scrollBar.active ? "#94ffffff" : "#59ffffff"
            antialiasing: true
            Behavior on width { NumberAnimation { duration: 110 } }
            Behavior on color { ColorAnimation { duration: 110 } }
        }
        MouseArea {
            id: grip
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            property real hold: 0       // pointer offset inside the thumb
            function drag(position) {
                view.scrollTo((position - hold) / scrollBar.travel * view.maximumScroll, false)
            }
            onPressed: function(mouse) {
                const inside = mouse.y >= thumb.y && mouse.y <= thumb.y + thumb.height
                hold = inside ? mouse.y - thumb.y : thumb.height / 2
                drag(mouse.y)
            }
            onPositionChanged: function(mouse) { if (pressed) drag(mouse.y) }
            Accessible.name: "Scroll transcript"
        }
    }
}
