// THE SONG TRACK's strip (PR7-D 0.8.0): the song's blocks in a row, bar by bar, where the on-screen keyboard is (KEYS |
// SONG beside it switches). Our own design, inspired by the song track of commercial drum software.
//
// Drag a groove from the GROOVES list (or a MIDI file) onto it: a block. Drag a block to move it; drag its right edge to
// make it longer (the groove repeats) or shorter. Click a block to choose it (DELETE removes it); right-click for
// DUPLICATE, REMOVE, MUTE, SONG PART and CHANGE TEMPO. Click the bar numbers to put PLAY's start there. While the DAW
// plays, the song plays with it (bar 1 is the DAW's bar 1); PLAY plays it with the DAW stopped. EXPORT MIDI: the song
// as one MIDI file (click to save, drag to a DAW track).
#pragma once

#include "PluginProcessor.h"
#include "ui/DrumSeqPage.h"

class SongTrack final : public juce::Component,
                        public juce::DragAndDropTarget,
                        public juce::FileDragAndDropTarget,
                        private juce::ChangeListener,
                        private juce::ScrollBar::Listener,
                        private juce::Timer
{
public:
    explicit SongTrack (ParagonX1AudioProcessor&);
    ~SongTrack() override;

    // A groove dragged from the GROOVES list ("groove:<row>") dropped at a beat: MainView asks the page for it.
    std::function<void (int row, double beat)> onGrooveDropped;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    // 0.95.0: LINKED / UNLINKED from PR7-S: a click unlinks, or (unlinked) offers RELINK's two versions; `relink` is the
    // choice (true: take PR7-S's). The button shows only for a song PR7-S laid out.
    void showLinkMenu();
    void relink (bool takeStudiosVersion);
    void syncLinked();
    juce::TextButton& getLinkedButton() noexcept { return linked; }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void togglePlay();   // PLAY's click: stop the song, else play it from PLAY's start (0.66.0: also the GRID EDITOR's space bar)
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int x, int y) override;

    // For tests and snapshots.
    int getChosen() const noexcept { return chosen; }
    void choose (int block) { chosen = block; repaint(); }
    double beatAt (float x) const noexcept;      // on the lane, not snapped
    float xOf (double beat) const noexcept;
    juce::Rectangle<int> getLane() const noexcept { return lane; }
    void showMenuFor (int block, double atBeat = -1.0);   // as right-clicking it (at that beat: SPLIT HERE's place)
    juce::PopupMenu menuFor (int block, double atBeat = -1.0);
    // 0.64.0: the menu for several blocks chosen together (MUTE / UNMUTE, MERGE, REMOVE, SONG PART, QUANTIZE, VELOCITY,
    // LOOP THEM).
    juce::PopupMenu menuForChosen();
    // Its MIDI as dragged out (tests: the description; MainView gives a drag outside the plugin this file).
    static constexpr const char* blocksPrefix = "songblocks:";
    static std::vector<int> blocksIn (const juce::String& description);
    // EDIT BLOCK... (0.9.0): MainView opens the block editor (since 0.46.0 the GRID EDITOR) on it.
    std::function<void (int block)> onEditBlock;
    // EDIT MIDI (0.46.0, the manual's 7.3): EDIT PLAY STYLE on a block (right-click > EDIT MIDI, the P key); a
    // double-click or the block's small arrow (top left) opens whichever of the two was used last (onEditMidi), the
    // arrow again closes it. While EDIT PLAY STYLE is open: SHIFT-click adds blocks to (or takes them from) what it
    // works on (`setMultiChoose`), the chosen instruments' notes are lit (`setHighlight`) and REC is off.
    std::function<void (int block)> onPlayStyle, onEditMidi, onArrow;
    std::function<void()> onSelectionChanged;
    std::vector<int> getSelection() const;   // the chosen block, then any SHIFT-clicked ones
    void setSelection (std::vector<int>);
    void setMultiChoose (bool on) { multiChoose = on; if (! on) also.clear(); repaint(); }
    void setHighlight (song::SlotMask slots) { if (slots != highlight) { highlight = slots; repaint (lane); } }
    void setRecordingAllowed (bool);
    juce::Rectangle<float> arrowOf (int block) const;   // where its small arrow is
    // THE SONG CREATOR (0.10.0): CREATOR opens it; a groove dragged from its columns ("creator:<part>:<index>") dropped at
    // a beat; USE WITH SONG CREATOR on a block (its groove's file).
    std::function<void()> onOpenCreator;
    std::function<void (int part, int index, double beat)> onCreatorDropped;
    std::function<void (const juce::File&)> onUseWithCreator;
    juce::TextButton& getCreatorButton() noexcept { return creator; }

    // TEMPO AND TIME (0.11.0): the strip shows the BLOCKS (to arrange), the TEMPO (the song's tempo changes as a line over
    // them: double-click adds one, drag one to move it, right-click for RAMP TO THE NEXT / REMOVE) or the TIME (the
    // time signature changes: double-click or right-click a bar to set its time signature). TRACK...: IMPORT MIDI FILE...,
    // REMOVE ALL TEMPO CHANGES, REMOVE ALL TIME SIGNATURE CHANGES.
    enum class View { blocks, tempo, time };
    void setView (View);
    View getView() const noexcept { return view; }
    juce::PopupMenu trackMenu();
    juce::PopupMenu tempoMenu (int index);
    juce::PopupMenu meterMenu (double beat);
    int tempoAt (juce::Point<float>) const;          // the tempo change drawn there (-1: none)
    juce::Point<float> pointOf (const song::TempoPoint&) const;
    double bpmAtY (float y) const noexcept;
    void importMidi (const juce::File&, bool withTempo);

    // RECORD and BOUNCE (0.12.0): REC arms recording (the notes played while the song plays go into it); TRACK... > BOUNCE
    // TO AUDIO... renders the song to WAV files (on a thread of its own: the plugin plays on; the status line shows how
    // far), in the folder chosen.
    juce::TextButton& getRecordButton() noexcept { return record; }
    // FOLLOW DAW (0.12.0): the song plays with the DAW (on) or only with PLAY (off); after EXPORT MIDI with it on, a
    // reminder in the status line (the song on a DAW track as well would play every hit twice).
    juce::TextButton& getFollowButton() noexcept { return follow; }
    // THE LOOP AREA and THE CLICK (0.44.0): LOOP turns PLAY's loop on or off (with none set yet: the chosen block's bars,
    // else four bars from PLAY's start); drag along the bar numbers to set it; right-click them, or a block (LOOP THIS
    // BLOCK), for more. CLICK...: the metronome while the song plays: off, while REC is armed, or always.
    juce::TextButton& getLoopButton() noexcept { return loop; }
    // THE CUT TOOL (0.63.0): on, a click on a block cuts it in two there: on the nearest bar line, or with ALT held on
    // the nearest beat. CUT (or the C key) switches it; ESCAPE leaves it.
    juce::TextButton& getCutButton() noexcept { return cutTool; }
    bool isCutting() const noexcept { return cutting; }
    void setCutting (bool);
    double cutPointAt (float x, bool onBeats) const;   // where a click there would cut (-1: not on a block, or its edge)
    juce::TextButton& getClickButton() noexcept { return click; }
    void toggleLoop();
    void setLoop (double fromBeat, double toBeat);   // on bar lines, on (one undo step)
    juce::PopupMenu clickMenu();
    juce::PopupMenu rulerMenu (double atBeat);
    void syncButtons();   // LOOP and CLICK as the song has them (the timer's; snapshots)
    juce::String getStatusText() const { return status.getText(); }
    void startBounce (const ParagonX1AudioProcessor::BounceOptions&, const juce::File& folder);
    bool isBouncing() const noexcept { return bounceThread != nullptr; }
    // 0.40.0, for the progress box: how far the bounce has got (-1: none running), and stopping it.
    double getBounceProgress() const;
    void cancelBounce();
    double getStartBeat() const noexcept { return startBeat; }

    // 0.43.0: a long song scrolls. The lane shows up to `barsShown` bars (32 at first; Ctrl / Cmd + the wheel zooms,
    // 4 to 256); the scroll bar under it, or the wheel, moves along; while the song plays the view follows it.
    double totalBeats() const noexcept;   // the song and two bars after it, at least 16 bars, to a bar line
    double scrollEnd() const noexcept;    // 0.85.0: how far the lane scrolls (past the song, as a DAW's timeline)
    double getViewStart() const noexcept { return viewStart; }
    void setViewStart (double beat);
    void setBarsShown (double bars);
    double getBarsShown() const noexcept { return barsShown; }
    juce::ScrollBar& getScrollBar() noexcept { return scroll; }
    juce::TextButton& getPlayButton() noexcept { return play; }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void scrollBarMoved (juce::ScrollBar*, double) override;
    void syncScroll();
    void edit (const std::function<void (song::Song&)>&);   // the song changed by `f`, as an undo step
    bool nearRightEdge (int block, juce::Point<float>) const;
    double beatsShown() const noexcept;
    void updateStatus();

    ParagonX1AudioProcessor& processor;
    juce::TextButton play { "PLAY" };
    MidiExportButton exportButton;
    juce::TextButton creator { "CREATOR..." }, track { "TRACK..." }, blocksView { "BLOCKS" }, tempoView { "TEMPO" }, timeView { "TIME" };
    View view = View::blocks;
    int dragTempo = -1;                       // a tempo change being dragged
    std::optional<song::Song> tempoDraft;     // ... the song as it would be (drawn while dragging)
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TextButton record { "REC" }, follow { "FOLLOW DAW" }, synced { "SYNCED TO DAW" }, linked { "LINKED" }, loop { "LOOP" }, click { "CLICK..." };
    juce::TextButton cutTool { "CUT" };   // 0.63.0
    bool cutting = false;
    double cutHover = -1.0;   // the cut a click would make where the mouse is (-1: none)
    double rulerFrom = -1.0;                      // a drag along the bar numbers: where it began (-1: none)
    std::optional<std::pair<double, double>> loopDraft;   // ... and the loop it would set
    juce::String note;          // a few seconds' note in the status line
    double noteUntil = 0.0;
    int seenStudioLoads = -1;   // (0.83.0) PR7-S's songs noted so far
    void showNote (const juce::String&, double seconds);
    struct BounceThread;
    std::unique_ptr<BounceThread> bounceThread;
    juce::String bounceNote;   // the last bounce's result, for the status line
    void askBounce();
    juce::Label status;
    juce::Rectangle<int> lane, ruler;
    int chosen = -1;
    std::vector<int> also;           // 0.46.0: more blocks chosen (SHIFT-click while EDIT PLAY STYLE is open)
    bool multiChoose = false;
    juce::String recordTip;
    song::SlotMask highlight = 0;    // ... and the drums whose notes are lit
    double startBeat = 0.0;   // where PLAY starts (the bar numbers clicked)
    // A block being moved or made longer, and where it would go.
    enum class Drag { none, move, resize, lasso } drag = Drag::none;
    // 0.64.0: THE SELECT BOX (a drag on an empty part of the lane), and the blocks chosen when it began (CTRL / SHIFT
    // add to them); a block dragged off the strip becomes a MIDI file's drag (FIND SIMILAR, a DAW track).
    juce::Point<float> lassoFrom, lassoTo;
    std::vector<int> lassoKept;
    void dragBlocksOut (std::vector<int> blocks);
    void removeChosen();
public:
    // 0.80.0: CTRL + C / V / D (also for tests): false when there was nothing to do.
    bool copyChosen();
    bool pasteClipboard();     // (0.82.0: some drums copied: onto the chosen blocks, in place of theirs)
    void copyDrums (const song::Block&, song::SlotMask drums);   // 0.82.0: COPY DRUMS > ...
    bool duplicateChosen();
private:
    double grabOffset = 0.0, dragBeat = 0.0;
    double dropBeat = -1.0;   // a groove or file over the lane: where it would go (-1: none)
    double shownPosition = -2.0;
    double viewStart = 0.0, barsShown = 32.0;
    juce::ScrollBar scroll { false };
};
