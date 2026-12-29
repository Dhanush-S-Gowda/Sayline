"use strict";

(() => {
  const demo = document.querySelector("#demo");
  const notch = document.querySelector("#notch");
  const topRow = notch.querySelector(".notch-top");
  const panel = document.querySelector("#panel");
  const status = document.querySelector("#status");
  const formattedText = document.querySelector("#formatted");
  const pendingText = document.querySelector("#pending");
  const toggle = document.querySelector("#demo-toggle");
  const toggleLabel = document.querySelector("#toggle-label");
  const hint = document.querySelector("#demo-hint");
  const announcement = document.querySelector("#announcement");
  const replay = document.querySelector("#replay");
  const reducedMotion = window.matchMedia("(prefers-reduced-motion: reduce)");

  // Each segment is what the recogniser hears, then the text the formatter settles on for it.
  // Spoken words such as "comma" or "full stop" are plain words, so they are kept as words.
  const samples = [
    [
      { heard: "hello world this is the new notch", text: "Hello world. This is the new notch." },
      { heard: "it grows as I speak and keeps the newest line in view", text: "It grows as I speak, and it keeps the newest line in view." },
      { heard: "comma full stop and new line are just words", text: "Comma, full stop, and new line are just words." },
      { heard: "the text is pasted once when I stop", text: "\nThe text is pasted once when I stop." }
    ],
    [
      { heard: "things to buy one milk two eggs three bread", text: "Things to buy:\n1. Milk\n2. Eggs\n3. Bread." }
    ],
    [
      { heard: "we tested nemo tron on the laptop", text: "We tested Nemotron on the laptop." },
      { heard: "nothing is typed until I stop", text: "Nothing is typed until I stop." }
    ]
  ];

  const START_DELAY_MS = 450;
  const COMMIT_DELAY_MS = 380;
  const CLOSE_DELAY_MS = 1400;
  const HIDE_DELAY_MS = 320;

  let previousSample = -1;
  let queue = [];
  let heardWords = [];   // recognised words not yet formatted
  let formatted = "";    // text already formatted
  let view = "notch";
  let state = "closed";  // closed | running | done
  let timer = 0;
  let closeTimer = 0;
  let hideTimer = 0;
  let focusBeforeOpen = null;

  function announce(message) {
    announcement.textContent = message;
  }

  function joinText(before, text) {
    if (!before) return text;
    return text.startsWith("\n") ? before + text : `${before} ${text}`;
  }

  function buildEvents(segments) {
    const events = [];
    for (const segment of segments) {
      for (const word of segment.heard.split(" ")) events.push({ type: "word", text: word });
      events.push({ type: "commit", text: segment.text });
    }
    return events;
  }

  function setView(next) {
    view = next;
    notch.dataset.view = next;
  }

  function setStatus(text) {
    status.textContent = text;
  }

  // Keep the shape at its natural height, but never taller than half the screen.
  function fit() {
    if (view === "open") {
      const maximum = Math.floor(window.innerHeight * 0.5);
      const natural = topRow.offsetHeight + panel.scrollHeight;
      notch.style.height = `${Math.min(natural, maximum)}px`;
      panel.scrollTop = panel.scrollHeight;
    } else {
      notch.style.height = `${topRow.offsetHeight}px`;
    }
  }

  function render() {
    formattedText.textContent = formatted;
    const gap = formatted && heardWords.length && !formatted.endsWith("\n") ? " " : "";
    pendingText.textContent = heardWords.length ? gap + heardWords.join(" ") : "";
    fit();
  }

  function step() {
    const event = queue.shift();
    if (!event) {
      stop();
      return;
    }
    if (event.type === "word") {
      heardWords.push(event.text);
      if (view !== "open") setView("open");
    } else {
      formatted = joinText(formatted, event.text);
      heardWords = [];
    }
    render();
    const wait = event.type === "word" ? 170 + Math.random() * 130 : COMMIT_DELAY_MS;
    timer = setTimeout(step, wait);
  }

  // Ends the sample: the last words are finished, the text is pasted once, then the notch closes.
  function stop() {
    clearTimeout(timer);
    if (state !== "running") return;
    for (const event of queue) {
      if (event.type === "word") {
        heardWords.push(event.text);
      } else {
        formatted = joinText(formatted, event.text);
        heardWords = [];
      }
    }
    queue = [];
    if (heardWords.length) {
      const tail = heardWords.join(" ");
      formatted = joinText(formatted, `${tail.charAt(0).toUpperCase()}${tail.slice(1)}.`);
      heardWords = [];
    }
    state = "done";
    notch.classList.remove("is-live");
    // With reduced motion the finished text stays on screen until the viewer closes the demo.
    setView(reducedMotion.matches ? "open" : "notch");
    render();
    setStatus("Pasted");
    announce(`Pasted once at the cursor. Sample transcript: ${formatted}`);
    if (!reducedMotion.matches) closeTimer = setTimeout(closeDemo, CLOSE_DELAY_MS);
  }

  function play() {
    clearTimeout(timer);
    clearTimeout(closeTimer);
    // Pick a fresh sample on each replay without repeating the last one.
    const next = previousSample < 0
      ? Math.floor(Math.random() * samples.length)
      : (previousSample + 1 + Math.floor(Math.random() * (samples.length - 1))) % samples.length;
    previousSample = next;
    queue = buildEvents(samples[next]);
    formatted = "";
    heardWords = [];
    state = "running";
    notch.classList.add("is-live");
    setView("notch");
    setStatus("Listening…");
    render();
    announce("Playing a simulated dictation sample. No microphone is used.");
    if (reducedMotion.matches) {
      stop();
      return;
    }
    timer = setTimeout(step, START_DELAY_MS);
  }

  function closeDemo() {
    clearTimeout(timer);
    clearTimeout(closeTimer);
    if (state === "closed" || demo.hidden) return;
    const shouldRestoreFocus = demo.contains(document.activeElement);
    state = "closed";
    notch.classList.remove("is-live", "is-in");
    toggle.setAttribute("aria-expanded", "false");
    toggleLabel.textContent = "Try the demo";
    hint.textContent = "Click above or press the shortcut.";
    announce("Demo closed.");
    if (shouldRestoreFocus) {
      const target = focusBeforeOpen?.isConnected && focusBeforeOpen !== document.body ? focusBeforeOpen : toggle;
      target.focus({ preventScroll: true });
    }
    hideTimer = setTimeout(() => {
      if (state === "closed") demo.hidden = true;
    }, reducedMotion.matches ? 0 : HIDE_DELAY_MS);
  }

  function openDemo() {
    clearTimeout(hideTimer);
    if (demo.hidden) {
      focusBeforeOpen = document.activeElement;
      demo.hidden = false;
      // Read the hidden start position first so the slide-out transition runs.
      notch.classList.remove("is-in");
      void notch.offsetHeight;
    }
    notch.classList.add("is-in");
    toggle.setAttribute("aria-expanded", "true");
    toggleLabel.textContent = "Close demo";
    hint.textContent = "Press Ctrl+Space to stop and paste early. Press Esc to close.";
    play();
  }

  function toggleDemo() {
    if (state === "running") stop();
    else if (state === "done") closeDemo();
    else openDemo();
  }

  toggle.addEventListener("click", toggleDemo);
  toggle.disabled = false;
  replay.addEventListener("click", play);

  document.addEventListener("keydown", (event) => {
    if (event.isComposing) return;
    const isShortcut = event.ctrlKey && !event.metaKey && !event.altKey && !event.shiftKey && event.code === "Space";
    if (isShortcut) {
      event.preventDefault();
      if (!event.repeat) toggleDemo();
    } else if (event.key === "Escape" && state !== "closed") {
      event.preventDefault();
      closeDemo();
    }
  });

  window.addEventListener("resize", () => {
    if (!demo.hidden) fit();
  });
  document.addEventListener("visibilitychange", () => {
    if (document.hidden) stop();
  });
  reducedMotion.addEventListener("change", () => {
    if (reducedMotion.matches) stop();
  });
})();
