import QtQuick

// Scripted stand-in for `dictation`, with the same property names, for --preview.
// It plays every case the window has, one after the other, and names each one on
// the terminal. (QML methods cannot be capitalised, so finish() is Toggle().)
QtObject {
    id: demo

    property string stage: "hidden"
    property string status: ""
    property string heard: ""
    property string formatted: ""
    property string pending: ""
    property double level: 0
    property int elapsed: 0

    // `text` is what the formatter ends up with; `right|wrong words` shows a
    // misheard word being corrected. `hold` keeps listening after the last word.
    readonly property var cases: [
        { name: "Short dictation, with a misheard word corrected", end: "Pasted",
          text: "Can you check if Sayline|say line works on the new laptop? I will send the notes after lunch." },
        { name: "A list, the panel grows line by line", end: "Pasted",
          text: "Here is the plan for the release, which I would like to get out before the end of the week.\n\n"
                + "1. Finish the window and check every transition on a real screen.\n"
                + "2. Make sure the clipboard holds exactly what was said.\n"
                + "3. Write the release notes.\n\n"
                + "If anything looks wrong, say so today and we will fix it first." },
        { name: "Long text: stops at half the screen, then scrolls (try the wheel and the scroll bar)",
          end: "Pasted", fast: true, hold: 12000, text: longText() },
        { name: "First start: the speech model loads, then the paste fails", load: true,
          end: "Copied, press Ctrl+V", text: "This text stays in the clipboard, so nothing is lost." },
        { name: "Nothing was said", end: "", hold: 3000, text: "" },
        { name: "An error before listening", error: "No microphone found. Choose an input in KDE Sound settings.",
          load: true, text: "" },
        { name: "An error while speaking", error: "Speech server disconnected.",
          text: "I was in the middle of a sentence when the" }
    ]
    property int index: -1
    property var script: []
    property int count: 0
    property int tick: 0
    property var action: null

    function longText() {
        const parts = []
        for (let i = 1; i <= 9; ++i)
            parts.push("This is paragraph " + i + " of a long dictation. The panel grows until it reaches half "
                       + "of the screen. From then on the older lines move up, and the newest words stay in view.")
        return parts.join("\n\n")
    }
    function words(text) {
        const out = []
        const re = /(\s*)([^\s|]+)(?:\|([a-z]+ ?[a-z]*))?/g
        let match
        while ((match = re.exec(text)) !== null) {
            out.push({ gap: match[1], word: match[2],
                       heard: match[3] || match[2].replace(/[.,:?]/g, "").toLowerCase() })
        }
        return out
    }
    // The newest three words are still undecided.
    function show(total, decided) {
        let done = "", wait = "", raw = ""
        for (let i = 0; i < total; ++i) {
            raw += (i ? " " : "") + script[i].heard
            if (i < decided)
                done += script[i].gap + script[i].word
            else
                wait += (wait ? " " : "") + script[i].heard
        }
        formatted = done
        pending = wait
        heard = raw
    }
    function later(delay, what) {
        action = what
        next.interval = delay
        next.restart()
    }
    function play() {
        index = (index + 1) % cases.length
        const now = cases[index]
        console.info("Case " + (index + 1) + " of " + cases.length + ": " + now.name)
        script = words(now.text)
        count = 0; tick = 0; elapsed = 0; level = 0
        formatted = ""; pending = ""; heard = ""
        if (now.load) {
            status = "Loading Nemotron…"
            stage = "preparing"
            later(2500, now.error ? fail : listen)
        } else {
            listen()
        }
    }
    function listen() {
        status = "Listening…"
        stage = "listening"
        later(1500, function() { speech.start() })
    }
    function said() {
        const now = cases[index]
        if (now.error)
            fail()
        else
            later(now.hold || 1500, finish)
    }
    function fail() {
        level = 0
        status = cases[index].error
        stage = "error"
        later(4000, hide)
    }
    function finish() {
        if (stage !== "listening")
            return
        level = 0
        if (count === 0) {
            hide()
            return
        }
        status = "Finishing…"
        stage = "finishing"
        later(900, function() {
            show(count, count)
            status = cases[index].end || "Pasted"
            stage = "done"
            later(1400, hide)
        })
    }
    function hide() {
        stage = "hidden"
        later(2500, play)
    }

    property Timer next: Timer {
        interval: 1500
        running: true
        onTriggered: demo.action ? demo.action() : demo.play()
    }
    property Timer speech: Timer {
        interval: 90
        repeat: true
        onTriggered: {
            if (demo.stage !== "listening") {
                stop()
                return
            }
            demo.tick += 1
            demo.elapsed = Math.floor(demo.tick * interval / 1000)
            demo.level = 0.12 + 0.55 * Math.abs(Math.sin(demo.tick * 0.53) * Math.sin(demo.tick * 0.17))
            if (!demo.cases[demo.index].fast && demo.tick % 3)
                return
            demo.count = Math.min(demo.count + 1, demo.script.length)
            demo.show(demo.count, Math.max(0, demo.count - 3))
            if (demo.count === demo.script.length) {
                stop()
                demo.said()
            }
        }
    }
}
