import QtQuick
import QtQuick.Window

// The notch: a fixed, transparent surface hanging from the top of the screen.
// Only the black shape inside it moves. See docs/NOTCH_SPEC.md.
Window {
    id: root

    width: 700
    // Height is bound below, and only while hidden: never resized when visible.
    // It fits the limit on the tallest screen, as the next one is not known yet.
    color: "transparent"
    title: "Sayline"
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.WindowDoesNotAcceptFocus
    visible: !remapping && (wantShown || heightSpring.value > 0.5)

    readonly property var model: previewMode ? demo.item : dictation
    readonly property string stage: model ? model.stage : "hidden"
    readonly property bool wantShown: stage !== "hidden"
    readonly property bool hasText: model ? (model.formatted !== "" || model.pending !== "") : false
    readonly property bool openWanted: hasText && (stage === "listening" || stage === "finishing")
    readonly property string view: !wantShown ? "hidden" : (openWanted ? "open" : "notch")
    readonly property rect inputRect: heldRect

    // Geometry
    readonly property int notchWidth: 210
    readonly property int notchHeight: 34
    readonly property int openWidth: Math.min(620, width - 44)
    readonly property int headerHeight: 34
    readonly property int sidePadding: 24
    readonly property int bottomPadding: 18
    // Half of the screen it is on now.
    readonly property int maximumShapeHeight: Math.floor(Screen.height * 0.5)
    readonly property int maximumHeight: Math.min(maximumShapeHeight, height - 8)
    readonly property real centre: width / 2
    // Whole pixels (an even width keeps both sides on the grid), so edges stay crisp.
    readonly property int shownWidth: 2 * Math.round(Math.max(0, Math.min(widthSpring.value, width - 30)) / 2)
    readonly property int shownHeight: Math.round(Math.max(0, Math.min(heightSpring.value, maximumHeight)))
    readonly property real bodyLeft: centre - shownWidth / 2
    readonly property real openness: opennessFor(shownWidth)

    // What is on screen. It freezes while the window leaves, so nothing blanks mid-animation.
    property string shownStage: "preparing"
    property string shownStatus: ""
    property string shownHeard: ""
    property string shownFormatted: ""
    property string shownPending: ""
    property int shownElapsed: 0

    property bool shapeOpen: false     // follows openWanted, after the text has faded out
    property bool expanding: false     // the notch is still unfolding into the panel
    property real bodyAlpha: 0
    property int textHeightHeld: 0     // grows at once, shrinks only once it has settled
    property rect heldRect: Qt.rect(0, 0, 0, 0)
    property bool remapping: false     // off screen for a moment, between two sessions
    property string previousStage: "hidden"

    readonly property var snapshot: model ? [model.stage, model.status, model.heard, model.formatted,
                                             model.pending, model.elapsed] : null
    function sync() {
        if (!model || model.stage === "hidden")
            return
        shownStage = model.stage
        shownStatus = model.status
        if (model.stage === "preparing") {
            shownHeard = ""; shownFormatted = ""; shownPending = ""
            transcript.reset()
        } else if (openWanted) {
            shownHeard = model.heard
            shownFormatted = model.formatted
            shownPending = model.pending
        }
        shownElapsed = model.elapsed
    }
    onSnapshotChanged: sync()
    // A surface is placed when it is mapped. A session that starts while the last
    // one is still on screen maps a new one, on the monitor now in use.
    onStageChanged: {
        // A session that fails as it starts goes straight to `error`.
        const started = stage !== previousStage
            && (stage === "preparing"
                || (stage === "error" && (previousStage === "done" || previousStage === "hidden")))
        // Not `visible`: it may already have followed this very change.
        const onScreen = previousStage !== "hidden" || heightSpring.value > 0.5
        previousStage = stage
        if (started && onScreen && !previewMode)
            remap()
    }
    function remap() {
        remapping = true
        closeDelay.stop()
        fadeIn.stop()
        fadeOut.stop()
        bodyAlpha = 0
        shapeOpen = false
        expanding = false
        textHeightHeld = 0
        widthSpring.value = 150
        widthSpring.velocity = 0
        heightSpring.value = 0         // slides out of the top edge again
        heightSpring.velocity = 0
        Qt.callLater(endRemap)
    }
    function endRemap() { remapping = false }
    onOpenWantedChanged: {
        if (openWanted) {
            closeDelay.stop()
            fadeOut.stop()
            const unfolding = !shapeOpen
            if (unfolding)
                transcript.reset()
            sync()
            if (unfolding) {
                textHeightHeld = wantedTextHeight
                expanding = true
                shapeOpen = true
            }
            fadeIn.restart()
        } else {
            fadeIn.stop()
            fadeOut.restart()
            closeDelay.restart()
        }
    }
    onWantShownChanged: {
        if (wantShown && (!visible || heightSpring.value <= 0.5)) {
            widthSpring.value = 150     // a new session unfolds from a narrower notch
            widthSpring.velocity = 0
        }
    }

    Timer {
        id: closeDelay
        interval: 80
        onTriggered: {
            root.shapeOpen = false
            root.expanding = false
            root.textHeightHeld = 0
        }
    }
    SequentialAnimation {
        id: fadeIn
        PauseAnimation { duration: 90 }
        NumberAnimation { target: root; property: "bodyAlpha"; to: 1; duration: 220; easing.type: Easing.OutCubic }
    }
    NumberAnimation { id: fadeOut; target: root; property: "bodyAlpha"; to: 0; duration: 80 }

    // Sizes the shape is heading for
    readonly property bool statusShown: shownStage !== "listening"
    readonly property real statusMaximum: 402
    readonly property bool statusWraps: statusMetrics.advanceWidth > statusMaximum
    readonly property int statusWidth: Math.ceil(Math.min(statusMetrics.advanceWidth + 2, statusMaximum))
    readonly property int notchTargetWidth: statusShown && shownStatus !== ""
        ? Math.max(notchWidth, Math.min(460, statusWidth + 58)) : notchWidth
    readonly property int notchTargetHeight: statusShown && shownStage !== "finishing" && statusWraps
        ? 54 : notchHeight
    readonly property int wantedTextHeight: Math.ceil(transcript.visibleTextHeight)
    onWantedTextHeightChanged: holdText()
    function holdText() {
        if (!openWanted)
            return
        if (wantedTextHeight >= textHeightHeld) {
            shrinkDelay.stop()
            textHeightHeld = wantedTextHeight
        } else {
            shrinkDelay.restart()
        }
    }
    onShownFormattedChanged: holdText()
    onShownPendingChanged: holdText()
    Timer {
        id: shrinkDelay
        interval: 350
        onTriggered: if (root.openWanted) root.textHeightHeld = root.wantedTextHeight
    }
    readonly property int openTargetHeight: Math.min(maximumHeight,
        headerHeight + transcript.heardHeight + textHeightHeld + bottomPadding)
    // Leaving from a wider or taller shape goes through the notch first.
    readonly property bool stillLarge: heightSpring.value > 40 || widthSpring.value > notchTargetWidth + 24
    readonly property int targetWidth: shapeOpen ? openWidth
        : wantShown ? notchTargetWidth
        : (stillLarge ? notchWidth : 170)
    readonly property int targetHeight: shapeOpen ? openTargetHeight
        : wantShown ? notchTargetHeight
        : (stillLarge ? notchHeight : 0)

    Spring {
        id: widthSpring
        value: 150
        target: root.targetWidth
        response: root.shapeOpen ? 0.42 : 0.32
        damping: root.shapeOpen ? 0.8 : 1
    }
    Spring {
        id: heightSpring
        target: root.targetHeight
        // Unfolding overshoots a hair, a new line is quick and soft, closing never bounces.
        response: root.expanding ? 0.42 : (root.shapeOpen ? 0.3 : (root.wantShown ? 0.32 : 0.28))
        damping: root.expanding ? 0.8 : (root.shapeOpen ? 0.95 : 1)
        onMovingChanged: {
            if (!moving) {
                root.expanding = false
                if (!root.wantShown && value === 0) {
                    widthSpring.value = widthSpring.target   // nothing moves while hidden
                    widthSpring.velocity = 0
                }
                root.settleInput()
            }
        }
    }

    // The click mask: the union of start and target while moving, then the target.
    readonly property rect targetRect: {
        if (targetHeight <= 0)
            return Qt.rect(0, 0, 0, 0)
        const ear = earFor(targetWidth)
        const left = Math.floor(centre - targetWidth / 2 - ear)
        return Qt.rect(left, 0, Math.ceil(centre + targetWidth / 2 + ear) - left, targetHeight)
    }
    function opennessFor(bodyWidth) {
        return Math.max(0, Math.min(1, (bodyWidth - notchWidth) / (openWidth - notchWidth)))
    }
    function earFor(bodyWidth) { return 8 + 6 * opennessFor(bodyWidth) }
    function settleInput() {
        if (!heightSpring.moving && !widthSpring.moving)
            heldRect = targetRect
    }
    onTargetRectChanged: {
        const a = heldRect, b = targetRect
        if (a.width <= 0) {
            heldRect = b
        } else if (b.width > 0) {
            const x = Math.min(a.x, b.x)
            heldRect = Qt.rect(x, 0, Math.max(a.x + a.width, b.x + b.width) - x,
                               Math.max(a.height, b.height))
        }
        Qt.callLater(settleInput)
    }
    Connections {
        target: widthSpring
        function onMovingChanged() { if (!widthSpring.moving) root.settleInput() }
    }

    Loader {
        id: demo
        active: previewMode
        sourceComponent: DemoModel {}
    }
    Binding {
        target: root
        property: "height"
        value: Math.floor(root.tallestScreen() * 0.5) + 8
        when: !root.visible
        restoreMode: Binding.RestoreNone
    }
    Component.onCompleted: sync()

    function tallestScreen() {
        let tallest = Screen.height
        const screens = Qt.application.screens
        for (let i = 0; i < screens.length; ++i)
            tallest = Math.max(tallest, screens[i].height)
        return tallest
    }

    function clock(seconds) {
        const s = seconds % 60
        return Math.floor(seconds / 60) + ":" + (s < 10 ? "0" : "") + s
    }

    NotchShape {
        objectName: "notchShape"
        x: root.bodyLeft - ear
        bodyWidth: root.shownWidth
        bodyHeight: root.shownHeight
        earRadius: root.earFor(root.shownWidth)
        cornerRadius: 14 + 12 * root.openness
    }

    // Transcript: fixed in surface coordinates, revealed by the growing shape.
    Item {
        id: bodyClip
        x: Math.round(root.bodyLeft) + 8
        y: root.headerHeight
        width: Math.max(0, Math.round(root.shownWidth) - 16)
        height: Math.max(0, root.shownHeight - y - 7)
        clip: true
        // Also held back until the shape is nearly wide enough, so no word is sliced.
        opacity: root.bodyAlpha * Math.max(0, Math.min(1, (root.openness - 0.78) / 0.18))
        visible: opacity > 0

        TranscriptView {
            id: transcript
            x: Math.round(root.centre - width / 2) - bodyClip.x
            y: 2
            width: root.openWidth - 2 * root.sidePadding
            heard: root.shownHeard
            formatted: root.shownFormatted
            pending: root.shownPending
            maximumTextHeight: root.maximumHeight - root.headerHeight - heardHeight - root.bottomPadding
            smoothScroll: root.bodyAlpha > 0
        }
        // Soft lower edge while the shape is still catching up with a new line.
        Rectangle {
            width: parent.width
            height: 16
            y: parent.height - height
            opacity: Math.max(0, Math.min(1, (root.openTargetHeight - root.shownHeight - 2) / 14))
            visible: root.shapeOpen && opacity > 0
            gradient: Gradient {
                GradientStop { position: 0; color: "#00050506" }
                GradientStop { position: 1; color: "#ff050506" }
            }
        }
    }

    // Header: what the notch shows. Its ends stay pinned to the shape's edges.
    Item {
        id: header
        x: root.bodyLeft
        width: root.shownWidth
        height: Math.min(root.shownHeight, root.notchTargetHeight)
        clip: true
        opacity: Math.max(0, Math.min(1, (root.shownHeight - 18) / 14))

        readonly property real middle: root.notchTargetHeight / 2
        // Ends sit at the notch inset when closed and line up with the text when open.
        readonly property real inset: Math.round(16 + (root.sidePadding - 16) * root.openness)
        readonly property bool listening: root.shownStage === "listening"
        readonly property bool finishing: root.shownStage === "finishing"
        readonly property bool pinnedLeft: finishing && root.shapeOpen && root.openWanted
        readonly property real groupLeft: pinnedLeft ? inset
            : Math.round((width - 18 - 8 - root.statusWidth) / 2)
        readonly property real timeLeft: width - inset - timeText.width
        // 0: the pencil stands beside the time. 1: it has made room for the stop button.
        property real stopRoom: root.openWanted && root.stage === "listening" ? 1 : 0
        Behavior on stopRoom { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }

        TextMetrics {
            id: statusMetrics
            text: root.shownStatus
            font: statusText.font
        }

        Item {
            id: indicator
            x: header.listening ? header.inset : header.groupLeft
            y: Math.round(header.middle - height / 2)
            width: header.listening ? waveform.implicitWidth : 18
            height: 18

            Waveform {
                id: waveform
                anchors.verticalCenter: parent.verticalCenter
                visible: header.listening
                active: header.listening && root.visible
                level: root.model && header.listening ? root.model.level : 0
            }
            BusyDots {
                visible: root.shownStage === "preparing" || header.finishing
                running: visible && root.visible && root.wantShown
            }
            CheckMark {
                visible: root.shownStage === "done"
                active: root.stage === "done" || (root.stage === "hidden" && root.shownStage === "done")
            }
            WarningGlyph {
                visible: root.shownStage === "error"
            }
        }

        Text {
            id: statusText
            objectName: "statusText"
            visible: root.statusShown
            x: header.groupLeft + 26
            y: Math.round(header.middle - height / 2)
            width: header.pinnedLeft ? Math.max(0, timeText.x - x - 12) : root.statusWidth
            text: root.shownStatus
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: header.finishing ? 1 : 2
            elide: Text.ElideRight
            color: "#e6ffffff"
            font.family: Qt.application.font.family
            font.pixelSize: 13
            font.weight: Font.Medium
            Accessible.name: text
        }
        NumberAnimation {
            id: statusFade
            target: statusText; property: "opacity"; from: 0; to: 1
            duration: 220; easing.type: Easing.OutCubic
        }
        Connections {
            target: root
            function onShownStageChanged() { statusFade.restart() }
        }

        Text {
            id: timeText
            x: header.timeLeft
            y: Math.round(header.middle - height / 2)
            width: Math.ceil(timeMetrics.advanceWidth)
            visible: header.listening || (header.finishing && root.shapeOpen)
            text: root.clock(root.shownElapsed)
            horizontalAlignment: Text.AlignRight
            color: "#8cffffff"
            font.family: Qt.application.font.family
            font.pixelSize: 13
            font.weight: Font.Medium
            font.features: ({ "tnum": 1 })
            TextMetrics {
                id: timeMetrics
                font: timeText.font
                text: root.shownElapsed >= 600 ? "00:00" : "0:00"
            }
        }

        StopButton {
            id: stopButton
            objectName: "stopButton"
            x: header.timeLeft - width - 10
            y: Math.round(header.middle - height / 2)
            readonly property bool wanted: root.openWanted && root.stage === "listening"
            opacity: wanted && header.stopRoom === 1 ? root.bodyAlpha : 0  // never over the pencil
            visible: opacity > 0
            enabled: wanted
            onClicked: previewMode ? root.model.finish() : root.model.Toggle()
        }
        WordsButton {
            objectName: "wordsButton"
            x: header.timeLeft - width - 4 - header.stopRoom * (stopButton.width + 10)
            y: Math.round(header.middle - height / 2)
            visible: header.listening && root.stage === "listening"
            onClicked: if (!previewMode) root.model.EditWords()  // the demo opens nothing
        }
    }

    onClosing: function(close) {
        if (!previewMode && dictation.stage !== "hidden") {
            close.accepted = false
            dictation.Toggle()
        }
    }
}
