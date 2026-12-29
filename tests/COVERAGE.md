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
