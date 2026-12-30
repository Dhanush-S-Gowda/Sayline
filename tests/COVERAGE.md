# SPEC (NOTCH_SPEC.md) to tests

Files: C = controller_test.cpp, W = window_test.cpp, U = engine/units_test.cpp,
M = engine/model_test.cpp (suite name), K = kwin_test.cjs, B = bridge_engine_test.cpp,
P = policy_test.cjs. **Not automated** rows give the reason.

## What the user sees
| Statement | Tests |
|---|---|
| Ctrl+Space toggles | K (registered shortcut calls ToggleOnWindow) |
| Small notch slides out of the top edge | W theNotchSlidesOutOfTheTopEdge, viewFollowsTheStage, theShapeHangsFromTheTopEdgeCentred |
| Centred on the monitor of the window in use | K, B (surface placement); W theShapeHangsFromTheTopEdgeCentred |
| Nothing else shown yet | W theNotchShowsNothingElseBeforeTheFirstWords |
| Panel grows down at the first words | W viewFollowsTheStage, unfoldsOutOfTheNotchWithoutAJump |
| One continuous black shape | W theShapeIsOneContinuousBlackPieceOnATransparentSurface |
| Transcript shown live | C heardFormattedAndPendingWhileListening; W mainTextIsFormattedThenPending... |
| Grows smoothly, downwards, for each new line | W growsSmoothlyAndOnlyDownwards, aSingleNewLineIsAnimated |
| All text visible until the maximum | W everythingIsVisibleUntilTheLimit |
| Maximum 50% of screen height, then stops | W neverTallerThanTheLimit, limitIsHalfTheScreen (window, window-tall, window-mixed) |
| Older lines move up, newest shown, scroll bar appears | W newestLineStaysInViewAfterTheLimit, scrollBarAppearsOnlyWhenNeeded |
| Ctrl+Space or stop button finishes | C stagesFromHiddenToDoneToHidden; W stopButtonCallsToggleExactlyOnce |
| Last words finished | C theLastWordsReachTheFinalText, serverThatNeverCommitsStillPublishes |
| Full text copied, pasted once | C finalTextIsTheEnginesAndIsCopiedAndPastedOnce, heardIsAllOfTheRecognisersText |
| Where the cursor is at that moment | C pasteKeysFollowTheAppFocused..., theTargetIsTheAppFocusedWhenTheKeysAreSent |
| Nothing typed into any app before | C nothingIsTypedOrCopiedBeforeStop |
| Panel shrinks into notch, shows result, slides away | W closingShrinksIntoTheNotchThenHides, theNotchShowsTheResult; C stagesFromHidden... |

## Removed: spoken punctuation
| Statement | Tests |
|---|---|
| Command phrases are ordinary words | C commandPhrases*; M commands; protocol commandPhrasesAndUnicodeAreKeptAsHeard |
| Toggle, setting, guide, formatPunctuation, spans, icon gone | P; C spokenPunctuationHasNoInterface; W namedItemsExistAndRemovedOnesDoNot |
| `punctuation_*` history fields gone | C historyHasNoPunctuationFields; P |

## dictation
| Statement | Tests |
|---|---|
| Properties and types notify with changed() | C propertiesAllNotifyWithChanged, changedIsEmitted... |
| stage values | C (every test), W viewIsOpenOnlyForText... |
| status one short line in preparing, finishing, done, error | C statusIsOneShortLine |
| heard is the recogniser's own text, all of it | C heardIsAllOfTheRecognisersText |
| formatted may contain newline; pending follows | C heardFormattedAndPending; W mainTextIsFormattedThenPending |
| level 0 to 1 | only `0 at finishing` (C elapsedCounts...). **Not automated**: no interface to feed audio |
| elapsed whole seconds, stops at finishing | C elapsedCountsWholeSeconds... |
| Toggle(), D-Bus interface unchanged | C dbusInterfaceUnchanged |
| Stage order | C stagesFromHiddenToDoneToHidden |
| done lasts 1400 ms | C stagesFromHiddenToDoneToHidden |
| error stays until toggle, which goes to hidden | C speechServerErrorStays..., unverifiedClipboard... |
| No words: hidden, no copy/paste/done/error, whatever the server answers | C stoppingBeforeAnythingWasSaid, stoppingWhilePreparingHides |
| finishing at most 4 s; late short word kept | C stoppingBeforeAnythingWasSaid, aShortWordStillOnItsWayIsNotLost |
| Toggle during finishing starts a new session after the paste | C toggleDuringFinishing..., aRememberedToggle... |

## Focus
| Statement | Tests |
|---|---|
| Bridge connected, no app: starts and ends `Copied, press Ctrl+V` | C aConnectedBridgeWithoutAnApp..., aSessionStartedWithoutAnApp... |
| Bridge not connected within 5 s: error | C aBridgeThatDoesNotConnect..., missingFocusWaitsBeforeStartingModel |
| Reports stay authenticated | C focusReportsOutsideDBusAreRejected; K, B (token) |
| `ready` over real D-Bus with the token | **Not automated**: C sets the bridge state directly |
| Notch activated at start: target activated and reported; none: no app, before ready | K focus cases, B theNotchActiveAtStart... |
| Notch activated later: last used window again, once, never reported | K focus cases, B theNotchActivatedLater... |
| Desktop and panels are no app; an ordinary shell window is one | K focus cases, B theDesktopAndPanelsAreNoApp |
| Placed on the target's monitor, also desktop or panel | K focus cases, B |
| The real compositor refusing or delaying activation | **Not automated** |

## Finishing
| Statement | Tests |
|---|---|
| Final text is finish() | C finalTextIsTheEngines... |
| No model or failing: recogniser's text, never fails | C brokenEngine..., missingModelFile..., aStepFailingLate...; U missingModel |
| Over 15 s: formatted + pending | C slowEngineIsGivenFifteenSeconds, lateResultOfAnOldSessionIsIgnored |
| ...but heard if those are older | C timeoutNeverDropsWordsTheEngineHasNotSeen |
| ClipboardWriter verifies, then paste keys only | clipboard_test; C published(); protocol (keys per app) |
| Verified means exactly the text, nothing more or less | clipboard anInexactReadBackNeverVerifies; C unverifiedClipboard... (extra newline) |
| Never backspaces | C published() exact keys; P |
| ydotool missing/failing, no focused app: done, Copied | C missingPasteTool..., failingPasteTool..., noFocusedApp... |
| Unverified clipboard: error, no keys | C unverifiedClipboard... |
| Delivered: done, Pasted | C (published) |
| Failure while listening/finishing copies heard, no keys | C aFailureCopiesTheHeardWords..., aFailureWithNothingHeard... |
| Server error after the last words changes nothing | C aServerErrorAfterTheLastWordsChangesNothing |
| status ends `Text copied.` only once verified | C aFailureCopies..., anUnverifiedCopyAfterAFailureIsNotClaimed |
| error survives idle shutdown | C anErrorSurvivesTheIdleShutdown |
| A real microphone or speech server failing | **Not automated**: stood in for by the server error message and fail() |

## Audio (A = audio_test.cpp, against a fake speech server)
| Statement | Tests |
|---|---|
| Audio kept until the session ends, never on disk; next session starts empty | A theAudioIsNeverWrittenToDisk (sandbox incl. TMPDIR), theNextSessionStartsWithEmptyAudio |
| Binary messages of exactly 2040 bytes, last filled with silence | A theAudioArrivesAsGiven..., every wireFault check |
| Text after first audio padded to frames of 8n bytes | A wireFault (frame size computed from payload size) |
| Dropped or erring server, mid-dictation or finishing: reconnect, all from the start, then live; no word twice or missing; shown text stays | A aLostConnectionLosesNothing |
| Server started again if it has ended | A aServerThatEndsIsStartedAgain |
| Three connections without progress: error, longest text copied | A threeConnections..., progressInBetweenStartsTheCountAgain |
| finishing waits while there is progress; 10 s without a message gives up | A aSlowServer..., tenSecondsWithoutAMessage... |
| Last 250 ms of the microphone buffer included | **Not automated**: needs a microphone |
| The real nemo-speech 4096-byte buffer | **Not automated**: only the sizes that avoid it are checked |

## Pasting is optional, Settings
| Statement | Tests |
|---|---|
| paste=never: no key, no ydotool, `Copied, press Ctrl+V`, copied once | C pasteNeverOnlyCopies |
| auto, missing file, unknown value behave as auto | C anyOtherSettingPastes, (missing file: all other C tests) |
| Read at every session start | C thePasteSettingIsReadAtEverySessionStart |
| `--paste never/auto` writes, exits 0, no bus or display, keeps other keys, starts nothing | paste_cli_test.sh |
| Other values: error, exit 1, file unchanged | paste_cli_test.sh |
| Setup does not require ydotool, says so in one line; other requirements still required | installer_test.sh |

## Editing the words
| Statement | Tests |
|---|---|
| `wordsButton`, accessible name, in shape and inputRect, left of stop | W theWordsButtonSitsLeftOfStop... |
| Visible and clickable only while listening | W theWordsButtonIsVisibleOnlyWhileListening |
| Quieter than the stop button | **Not automated**: look only |
| A click calls EditWords once, never Toggle; preview opens nothing | W aClickOnTheWordsButton..., theWordsButtonOfThePreview... |
| Opens the words file (default or $SAYLINE_WORDS), creates a missing one, keeps an existing one | C editWordsOpensTheWordsFile, editWordsCreatesAMissingFile... |
| Dictation goes on; this session copied only; the next pastes with the edited words | C afterEditingThisSessionIsOnlyCopied... |
| A failing open changes nothing and is logged | C anEditorThatCannotOpenChangesNothing |
| EditWords not on D-Bus | C editWordsIsForTheWindowNotForDBus (method kind; no bus in the test) |
| The user's real default editor | **Not automated**: a URL handler stands in |

## Window
| Statement | Tests |
|---|---|
| Fixed size, transparent, only the shape animates | W surfaceNeverChangesDuringASession, ...TransparentSurface |
| Never takes focus, stays on top | W staysOnTopAndNeverTakesFocus. Real compositor behaviour **not automated** |
| Top edge = top of usable area, centred | K, B; W theShapeHangsFromTheTopEdgeCentred |
| New session placed on the current monitor | C aNewSessionIsPlaced... (PlacementTarget); K second surface |
| New session over the old notch: hidden and shown once | W aNewSessionOverTheOldNotchHidesAndShowsOnce |
| No hide and show within one session | W oneSessionIsShownOnceAndHiddenOnce |
| ...KWin then places it on the current monitor | **Not automated**: real compositor; K places each new surface |
| inputRect is the visible shape | W inputRectIsTheVisibleShape |
| Clicks pass through outside (window mask set by C++) | **Not automated**: mask is applied outside Main.qml, compositor behaviour |
| view values; open only with text while listening/finishing | W viewIsOpenOnlyForText..., viewFollowsTheStage |
| Visible until closing animation ended | W closingShrinksIntoTheNotchThenHides |
| objectNames | W (OPEN, namedItemsExist...) |
| maximumShapeHeight 50% of its screen, whole pixels | W limitIsHalfTheScreen, theLimitIsAWholeNumberOfPixels (3 screen setups) |
| Surface no taller than needed (tallest screen) | W limitIsHalfTheScreen... |
| Moving a window to another screen changes the limit | **Not automated**: offscreen cannot place it as KWin does |
| Scroll bar only when taller; slim, inside, right | W scrollBarAppears..., theTextAreaIsAFlickableAndTheBarIsSlim |
| Scroll bar rounded | **Not automated**: look only |
| Bar draggable, wheel scrolls | W theScrollBarCanBeDragged, wheelReachesTheFirstLine... |
| transcriptView is a Flickable | W theTextAreaIsAFlickable... |
| Newest line kept unless scrolled up, until back at bottom | W wheelReaches..., aSmallScrollUp..., aNewSessionFollowsAgain |
| Shorter text: follows again when at bottom or all fits | W followingResumesWhen... (two) |
| formatted main, pending dimmer | W mainTextIsFormattedThenPendingAndPendingIsDimmer |
| Never markup | W untrustedTextIsShownLiterally..., markdownIsNotInterpretedEither |
| previewMode plays alone, ignores dictation | W previewPlaysByItself... |

## Files
| Statement | Tests |
|---|---|
| $SAYLINE_LM, else default data location | C theModelIsFoundWhereTheSpecSays |
| $SAYLINE_WORDS, else default config location | C listedWordsDefault..., theEnvironmentVariableReplaces... |
| One per line; `#` first = comment; `C#` a word | U wordList, hashes; C aHashInsideAWord... |
| Missing default file is created (comments + `Sayline`), used in the first session | C aMissingDefaultWordFileIsCreatedWithSayline |
| An existing file (also empty, comments only) is never changed | C anExistingWordFileIsNeverChanged |
| Nothing is created when $SAYLINE_WORDS is set | C nothingIsCreatedWhenTheEnvironmentNamesTheWordFile |
| Read at every session start | C listedWordsAreReadAtEverySessionStart |
| Up to 1 MiB read completely | C aWordFileOfOneMebibyte...; U hashes |

## Engine
| Statement | Tests |
|---|---|
| No Qt | build of tests/engine alone (CI engine job) |
| One thread only | **Not automated**: a usage rule |
| Never drops, adds, reorders words | M invariant, incremental, revisions, edges, sessions, long, commands, random |
| Only first-letter case changes | M random, invariant (word comparison) |
| Spoken list number to `1.` | U listNumbers; M listitems, invariant |
| List item written `1. Text`: one space, capital unless listed says otherwise | M listformat (every marker that appears, live and whole) |
| May replace heard words by a listed word | M listed, fulllist |
| Listed words keep the list's capitals | M listed, heardlisted |
| A listed heard word is never replaced by another | M heardlisted, fulllist |
| 200 entries of 64 bytes, file order | U wordLimits, hashes; M unused |
| Comments, blanks, duplicates do not count; ignored count | U wordLimits |
| words.limit logged, without the words | C theWordListIsLimited..., aListWithinTheLimits... |
| Result independent of update splitting (no loss/repeat) | M incremental, random, determinism |
| Ownership while building | not a behaviour |

## Scripts (INTERFACE.md)
fetch-model.sh: fetch_model_test.sh. install-kde.sh: installer_test.sh.
preview.sh: **not tested**, no behaviour is specified for it.
