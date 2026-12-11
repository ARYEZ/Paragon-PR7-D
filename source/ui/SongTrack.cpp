#include "SongTrack.h"

#include "ui/ParagonLookAndFeel.h"

namespace
{
    constexpr int barHeight = 24, rulerHeight = 16;
    const juce::String groovePrefix = "groove:", creatorPrefix = "creator:";

    bool isMidiFile (const juce::String& path)
    {
        return juce::File (path).hasFileExtension ("mid;midi");
    }
}

// BOUNCE (0.12.0): the bounce on a thread of its own (the plugin plays on).
struct SongTrack::BounceThread final : juce::Thread
{
    BounceThread (ParagonX1AudioProcessor& p, const ParagonX1AudioProcessor::BounceOptions& o, const juce::File& folder)
        : juce::Thread ("PR7-D bounce"), bouncer (p, o, folder) {}
    ~BounceThread() override
    {
        bouncer.cancel = true;
        stopThread (10000);
    }
    void run() override { files = bouncer.run(); }
    ParagonX1AudioProcessor::SongBouncer bouncer;   // made here, on the message thread
    juce::Array<juce::File> files;
};

double SongTrack::getBounceProgress() const
{
    if (bounceThread == nullptr || ! bounceThread->isThreadRunning())
        return -1.0;
    return (double) bounceThread->bouncer.progress.load();
}

void SongTrack::cancelBounce()
{
    if (bounceThread != nullptr)
        bounceThread->bouncer.cancel = true;
}

SongTrack::SongTrack (ParagonX1AudioProcessor& p) : processor (p)
{
    setWantsKeyboardFocus (true);
    play.setClickingTogglesState (false);
    play.setTooltip ("Play the song with your DAW stopped, from the place marked on the bar numbers (click them to move it). "
                     "While your DAW plays, the song plays with it.");
    play.onClick = [this] { togglePlay(); };
    addAndMakeVisible (play);
    exportButton.setTooltip ("The whole song as one MIDI file on the kit's notes: click to save it, drag it onto a DAW track.");
    exportButton.fileName = "PR7-D Song";
    // EXPORT MIDI with FOLLOW DAW on: a reminder (the song on a DAW track as well plays every hit twice).
    const auto remind = [this]
    {
        if (processor.getSong().playsWithDaw())
            showNote ("Playing the song from a DAW track? Turn FOLLOW DAW off, or each hit plays twice.", 10.0);
    };
    exportButton.makeDragFile = [this, remind]
    {
        remind();
        return processor.songDragFile();
    };
    exportButton.exportTo = [this, remind] (const juce::File& file)
    {
        file.deleteFile();
        juce::FileOutputStream out (file);
        const auto ok = out.openedOk() && processor.songToMidi().writeTo (out);
        remind();
        return ok;
    };
    addAndMakeVisible (exportButton);
    creator.setTooltip ("The song creator: a whole song from one groove and the grooves round it, by song structure.");
    creator.onClick = [this] { if (onOpenCreator != nullptr) onOpenCreator(); };
    addAndMakeVisible (creator);
    track.setTooltip ("IMPORT MIDI FILE... (a whole song, its tempo and time signatures if you like), and removing all tempo "
                      "or time signature changes.");
    track.onClick = [this] { trackMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&track)); };
    addAndMakeVisible (track);
    record.setClickingTogglesState (true);
    record.setTooltip ("Record: the notes you play (your DAW's MIDI, a controller, the keyboard) while the song plays go into it, "
                       "on top of the blocks there (or into a new RECORDED block). Click again to stop: the take is one undo step.");
    record.setColour (juce::TextButton::textColourOnId, ParagonColours::meterRed);   // armed: red (and the lane framed red)
    record.onClick = [this] { processor.setSongRecording (record.getToggleState()); };
    addAndMakeVisible (record);
    follow.setClickingTogglesState (true);
    follow.setToggleState (processor.getSong().followDaw, juce::dontSendNotification);
    synced.setToggleState (processor.getSong().syncedToDaw, juce::dontSendNotification);
    follow.setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
    follow.setTooltip ("On: the song plays with your DAW (bar 1 is your DAW's bar 1). Off: only with PLAY, your DAW playing or not. "
                       "Turn it off when the song's MIDI is on a DAW track (EXPORT MIDI dragged in), or every hit plays twice.");
    follow.onClick = [this]
    {
        const auto on = follow.getToggleState();
        edit ([on] (song::Song& s) { s.followDaw = on; s.syncedToDaw = s.syncedToDaw && on; });   // (0.92.0: SYNCED needs it)
        if (! on)
            showNote ("FOLLOW DAW off: the song plays only with PLAY.", 5.0);
    };
    addAndMakeVisible (follow);
    // 0.92.0: SYNCED TO DAW: SPACE (here and in the GRID EDITOR, in the plugin or its own window) is the DAW's play / stop.
    synced.setClickingTogglesState (true);
    synced.setToggleState (processor.getSong().syncedToDaw, juce::dontSendNotification);
    synced.setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
    synced.setTooltip ("On: the space bar on this strip and in the GRID EDITOR (in the plugin or its own window) starts and stops "
                       "your DAW, and the song plays with it (FOLLOW DAW comes on with it). Off: SPACE in the GRID EDITOR plays "
                       "the song track on its own.");
    synced.onClick = [this]
    {
        const auto on = synced.getToggleState();
        edit ([on] (song::Song& s) { s.syncedToDaw = on; s.followDaw = s.followDaw || on; });
        if (on)
            showNote ("SYNCED TO DAW: SPACE starts and stops your DAW; the song plays with it.", 5.0);
    };
    addAndMakeVisible (synced);
    // 0.95.0: LINKED / UNLINKED from PR7-S (shown only for a song PR7-S laid out).
    linked.setClickingTogglesState (false);
    linked.setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
    linked.setTooltip ("LINKED: this song track and PR7-S's track for it are one: edits here go to PR7-S, PR7-S's go here. "
                       "Click to UNLINK (when the song's MIDI is on a studio track): the two are separate, edits stay where you make "
                       "them, and the song track stops playing with the DAW (its own PLAY still plays it). Click again to relink, "
                       "taking PR7-S's version or sending this one to it.");
    linked.onClick = [this] { showLinkMenu(); };
    addChildComponent (linked);
    // THE LOOP AREA and THE CLICK (0.44.0).
    loop.setClickingTogglesState (false);
    loop.setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
    loop.setTooltip ("LOOP: PLAY goes round the loop area (shown on the bar numbers). Drag along the bar numbers to set it; "
                     "right-click a block: LOOP THIS BLOCK. With none set, the chosen block's bars (else four bars from PLAY's start).");
    loop.onClick = [this] { toggleLoop(); };
    addAndMakeVisible (loop);
    click.setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
    click.setTooltip ("THE CLICK: a metronome while the song plays (higher on each bar's first beat): off, only while REC is "
                      "armed, or always.");
    click.onClick = [this] { clickMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&click)); };
    addAndMakeVisible (click);
    // THE CUT TOOL (0.63.0).
    cutTool.setClickingTogglesState (true);
    cutTool.setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
    cutTool.setTooltip ("CUT (key 3 or C; 1 back to the pointer): click a block to cut it in two, on the nearest bar line (hold ALT: on the nearest beat). "
                        "Click CUT again, or press ESCAPE, to go back to moving blocks.");
    cutTool.onClick = [this] { setCutting (cutTool.getToggleState()); };
    addAndMakeVisible (cutTool);
    blocksView.setTooltip ("The blocks: arrange the song.");
    tempoView.setTooltip ("The song's tempo changes (used by PLAY and EXPORT MIDI; while your DAW plays, its tempo leads): "
                          "double-click to add one, drag one to move it, right-click it to glide to the next or remove it.");
    timeView.setTooltip ("The song's time signature changes: double-click or right-click a bar to set its time signature.");
    for (auto* b : { &blocksView, &tempoView, &timeView })
    {
        b->setRadioGroupId (0x7e40);
        b->setColour (juce::TextButton::textColourOnId, ParagonColours::accent);
        addAndMakeVisible (b);
    }
    blocksView.setToggleState (true, juce::dontSendNotification);
    blocksView.onClick = [this] { setView (View::blocks); };
    tempoView.onClick = [this] { setView (View::tempo); };
    timeView.onClick = [this] { setView (View::time); };
    status.setFont (juce::FontOptions (11.0f));
    status.setColour (juce::Label::textColourId, ParagonColours::textDim);
    status.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (status);
    processor.songBroadcaster.addChangeListener (this);
    updateStatus();
    // 0.43.0: the scroll bar under the lane (shown when the song is longer than the lane shows).
    scroll.setAutoHide (true);
    scroll.addListener (this);
    scroll.setColour (juce::ScrollBar::thumbColourId, ParagonColours::accent.withAlpha (0.6f));
    scroll.setColour (juce::ScrollBar::trackColourId, juce::Colour (0xff0d0a0e));
    addAndMakeVisible (scroll);   // (shown only while there's more song than the lane shows: auto-hide)
    // 0.85.0: no key or scroll bar here takes the keyboard (a JUCE button with it takes SPACE as its own click: FOLLOW
    // DAW or LOOP flipped instead of the DAW starting). SPACE isn't the strip's either: it goes on to the DAW, so it
    // starts and stops the DAW's transport (a host that passes a plug-in's unused keys on, as PR7-S does).
    for (auto* c : getChildren())
    {
        c->setWantsKeyboardFocus (false);
        c->setMouseClickGrabsKeyboardFocus (false);
    }
    syncScroll();
    startTimerHz (30);
}

SongTrack::~SongTrack()
{
    processor.songBroadcaster.removeChangeListener (this);
}

//==============================================================================
double SongTrack::totalBeats() const noexcept
{
    // At least 16 bars; the song and two bars after it when it's longer; to a bar line.
    const auto& s = processor.getSong();
    auto want = juce::jmax (16.0 * s.beatsPerBar(), s.endBeat() + 2.0 * s.beatsPerBarAt (s.endBeat()));
    for (const auto& t : s.tempos)
        want = juce::jmax (want, t.beat + s.beatsPerBarAt (t.beat));
    for (const auto line : s.barLines (want))
        if (line >= want - 1.0e-9)
            return line;
    return want;
}

double SongTrack::scrollEnd() const noexcept
{
    // 0.85.0: as far as the lane scrolls, like a DAW's timeline: past the song whatever its length (at least 1,000
    // bars, and always another 256 bars past what's shown, so the wheel keeps going).
    const auto bar = processor.getSong().beatsPerBar();
    return juce::jmax (totalBeats(), 1000.0 * bar, viewStart + beatsShown() + 256.0 * bar);
}

double SongTrack::beatsShown() const noexcept
{
    // 0.43.0: what the lane shows: `barsShown` bars (0.85.0: always, as a DAW's zoom; a short song no longer stretched
    // across the lane, the bars after it shown empty).
    return barsShown * processor.getSong().beatsPerBar();
}

double SongTrack::beatAt (float x) const noexcept
{
    return juce::jmax (0.0, viewStart + (double) (x - (float) lane.getX()) / juce::jmax (1, lane.getWidth()) * beatsShown());
}

float SongTrack::xOf (double beat) const noexcept
{
    return (float) lane.getX() + (float) ((beat - viewStart) / beatsShown()) * (float) lane.getWidth();
}

void SongTrack::setViewStart (double beat)
{
    const auto most = juce::jmax (0.0, scrollEnd() - beatsShown());
    beat = juce::jlimit (0.0, most, beat);
    if (std::abs (beat - viewStart) < 1.0e-9)
        return;
    viewStart = beat;
    syncScroll();
    repaint();
}

void SongTrack::setBarsShown (double bars)
{
    // Zoomed about the lane's middle.
    const auto middle = viewStart + 0.5 * beatsShown();
    barsShown = juce::jlimit (4.0, 256.0, bars);
    viewStart = juce::jmax (0.0, middle - 0.5 * beatsShown());
    syncScroll();
    setViewStart (viewStart);
    repaint();
}

void SongTrack::syncScroll()
{
    // The song's length changes with every edit (and undo): the bar's range follows, and the view stays inside it.
    const auto total = scrollEnd(), span = beatsShown();
    viewStart = juce::jlimit (0.0, juce::jmax (0.0, total - span), viewStart);
    scroll.setRangeLimits (0.0, total, juce::dontSendNotification);
    scroll.setCurrentRange (viewStart, span, juce::dontSendNotification);
    scroll.setSingleStepSize (processor.getSong().beatsPerBar());
}

void SongTrack::scrollBarMoved (juce::ScrollBar*, double start)
{
    viewStart = start;
    repaint();
}

void SongTrack::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        const auto step = wheel.deltaY != 0.0f ? wheel.deltaY : wheel.deltaX;
        setBarsShown (barsShown * (step > 0.0f ? 0.8 : 1.25));
        return;
    }
    const auto amount = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    if (beatsShown() < scrollEnd() - 1.0e-9)
        setViewStart (viewStart - (double) amount * (wheel.isReversed ? -1.0 : 1.0) * 0.5 * beatsShown());
    else
        Component::mouseWheelMove (e, wheel);
}

void SongTrack::resized()
{
    auto area = getLocalBounds();
    auto top = area.removeFromTop (barHeight);
    top.removeFromLeft (52);   // "SONG"
    play.setBounds (top.removeFromLeft (64).reduced (2, 2));
    record.setBounds (top.removeFromLeft (52).reduced (2, 2));
    exportButton.setBounds (top.removeFromLeft (104).reduced (2, 2));
    creator.setBounds (top.removeFromLeft (96).reduced (2, 2));
    track.setBounds (top.removeFromLeft (80).reduced (2, 2));
    top.removeFromLeft (8);
    blocksView.setBounds (top.removeFromLeft (62).reduced (2, 2));
    tempoView.setBounds (top.removeFromLeft (62).reduced (2, 2));
    timeView.setBounds (top.removeFromLeft (56).reduced (2, 2));
    top.removeFromLeft (8);
    follow.setBounds (top.removeFromLeft (98).reduced (2, 2));
    synced.setBounds (top.removeFromLeft (118).reduced (2, 2));
    if (linked.isVisible())
        linked.setBounds (top.removeFromLeft (92).reduced (2, 2));   // 0.95.0
    loop.setBounds (top.removeFromLeft (58).reduced (2, 2));    // 0.44.0
    click.setBounds (top.removeFromLeft (92).reduced (2, 2));
    top.removeFromLeft (8);
    cutTool.setBounds (top.removeFromLeft (52).reduced (2, 2));   // 0.63.0
    status.setBounds (top.reduced (8, 0));
    area.removeFromTop (2);
    ruler = area.removeFromTop (rulerHeight);
    scroll.setBounds (area.removeFromBottom (10).reduced (0, 1));   // 0.43.0
    lane = area;
    syncScroll();
}

// 0.95.0: UNLINK / RELINK from PR7-S.
void SongTrack::syncLinked()
{
    const auto& s = processor.getSong();
    const auto shown = s.studioLink.isNotEmpty();
    const auto on = s.isStudioLinked();
    if (shown != linked.isVisible())
    {
        linked.setVisible (shown);
        resized();
    }
    linked.setButtonText (on ? "LINKED" : "UNLINKED");
    linked.setToggleState (on, juce::dontSendNotification);
}

void SongTrack::showLinkMenu()
{
    if (processor.getSong().isStudioLinked())
    {
        if (processor.unlinkStudio())
            showNote ("UNLINKED from PR7-S: edits stay where you make them; the song track doesn't play with the DAW (PLAY still plays it).", 8.0);
        syncLinked();
        return;
    }
    juce::PopupMenu menu;
    menu.addSectionHeader ("RELINK WITH PR7-S");
    menu.addItem (1, processor.hasMissedStudioSong() ? "Take PR7-S's Version (it changed while unlinked)" : "Take PR7-S's Version");
    menu.addItem (2, "Send This Version To PR7-S");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&linked), [safe = juce::Component::SafePointer<SongTrack> (this)] (int r)
    {
        if (safe == nullptr || r == 0)
            return;
        safe->relink (r == 1);
    });
}

void SongTrack::relink (bool takeStudios)
{
    if (processor.relinkStudio (takeStudios))
        showNote (takeStudios ? "LINKED again: PR7-S's version taken." : "LINKED again: this version goes to PR7-S.", 6.0);
    else
        showNote ("Couldn't relink: PR7-S's song file isn't there any more.", 8.0);
    syncLinked();
}

void SongTrack::visibilityChanged()
{
    // Edits made while it was hidden (from the GROOVES page, undo, a project loaded) reached it as change messages; shown
    // now, it reads the song as it is.
    if (isVisible())
    {
        updateStatus();
        repaint();
    }
}

void SongTrack::updateStatus()
{
    const auto& s = processor.getSong();
    if (bounceThread != nullptr || bounceNote.isNotEmpty())
    {
        status.setText (bounceNote, juce::dontSendNotification);
        return;
    }
    if (note.isNotEmpty() && juce::Time::getMillisecondCounterHiRes() < noteUntil)
    {
        status.setText (note, juce::dontSendNotification);
        return;
    }
    if (s.isEmpty())
    {
        status.setText ("Drag grooves here from the GROOVES list (or MIDI files), or right-click a groove: ADD TO SONG.", juce::dontSendNotification);
        return;
    }
    // Its bars (whole ones, with the time signature changes), its time signatures and tempo.
    auto bars = 0;
    for (const auto line : s.barLines (s.endBeat()))
        bars += line < s.endBeat() - 1.0e-9 ? 1 : 0;
    juce::String text;
    text << (int) s.blocks.size() << (s.blocks.size() == 1 ? " block, " : " blocks, ") << bars << " bars in " << s.numerator << "/"
         << s.denominator;
    if (! s.meters.empty())
        text << " (" << (int) s.meters.size() << (s.meters.size() == 1 ? " time change)" : " time changes)");
    if (s.tempos.empty())
        text << ", the DAW's tempo";
    else
    {
        auto low = 1.0e9, high = 0.0;
        for (const auto& t : s.tempos)
        {
            low = juce::jmin (low, t.bpm);
            high = juce::jmax (high, t.bpm);
        }
        text << ", " << (juce::roundToInt (low) == juce::roundToInt (high) ? juce::String (juce::roundToInt (low))
                                                                            : juce::String (juce::roundToInt (low)) + "-" + juce::String (juce::roundToInt (high)))
             << " BPM";
    }
    text << (view == View::tempo ? ". Double-click: a tempo change; drag one; right-click it for more."
             : view == View::time ? ". Double-click or right-click a bar: its time signature."
                                  : ". Drag a block to move it (off the strip: its MIDI), its right edge to lengthen it; drag the empty lane to choose several; 3 cuts, 1 points; right-click for more.");
    status.setText (text, juce::dontSendNotification);
}

//==============================================================================
void SongTrack::paint (juce::Graphics& g)
{
    const auto& s = processor.getSong();
    const auto bar = s.beatsPerBar();
    const auto shown = scrollEnd();   // (0.85.0: the whole timeline; the lane shows a part of it, clipped)
    const auto pxPerBar = (float) lane.getWidth() * (float) (bar / beatsShown());

    g.setColour (ParagonColours::text);
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText ("SONG", 2, 0, 50, barHeight, juce::Justification::centredLeft, false);
    juce::Graphics::ScopedSaveState clipped (g);
    g.reduceClipRegion (ruler.getUnion (lane));
    const auto firstShown = viewStart - bar, lastShown = viewStart + beatsShown() + bar;

    // The lane and the bar lines (with the time signature changes), numbered (every 2nd or 4th when they're close); a
    // change's time signature by its bar's number.
    g.setColour (juce::Colour (0xff0d0a0e));
    g.fillRoundedRectangle (lane.toFloat(), 4.0f);
    const auto every = pxPerBar < 14.0f ? 4 : pxPerBar < 28.0f ? 2 : 1;
    g.setFont (juce::FontOptions (10.0f));
    const auto lines = s.barLines (juce::jmin (shown, lastShown));   // (only as far as the lane shows)
    for (int b = 0; b < (int) lines.size() && lines[(size_t) b] < shown + 1.0e-9; ++b)
    {
        const auto at = lines[(size_t) b];
        if (at < firstShown || at > lastShown)
            continue;
        const auto x = xOf (at);
        const auto change = std::any_of (s.meters.begin(), s.meters.end(), [at] (const song::Meter& m) { return std::abs (m.beat - at) < 1.0e-9; })
                         || (b == 0 && (view == View::time || ! s.meters.empty()));
        g.setColour (change ? ParagonColours::text.withAlpha (0.7f) : ParagonColours::panelEdge.withAlpha (b % every == 0 ? 1.0f : 0.45f));
        g.drawVerticalLine (juce::roundToInt (x), (float) lane.getY(), (float) lane.getBottom());
        if ((b % every == 0 || change) && at < shown - 1.0e-9)
        {
            g.setColour (ParagonColours::textDim);
            g.drawText (juce::String (b + 1), juce::roundToInt (x) + 3, ruler.getY(), 30, ruler.getHeight(), juce::Justification::centredLeft, false);
            if (change)
            {
                const auto m = s.meterAt (at);
                ParagonColours::setFill (g, ParagonColours::accent, getLocalBounds());
                ParagonColours::setTextFill (g, ParagonColours::accent, ParagonColours::textSpan (g.getCurrentFont(), juce::String (m.numerator) + "/" + juce::String (m.denominator), juce::Rectangle<float> ((float) (juce::roundToInt (x) + 18), (float) (ruler.getY()), (float) (34), (float) (ruler.getHeight())), juce::Justification::centredLeft));
                g.drawText (juce::String (m.numerator) + "/" + juce::String (m.denominator), juce::roundToInt (x) + 18, ruler.getY(), 34,
                            ruler.getHeight(), juce::Justification::centredLeft, false);
                ParagonColours::setFill (g, ParagonColours::accent, getLocalBounds());
            }
        }
    }

    // The blocks: their SONG PART's colour, their name, their hits (a tick each: kicks low, cymbals high), where the
    // groove starts again (a faint line), MUTED greyed.
    for (int i = 0; i < (int) s.blocks.size(); ++i)
    {
        const auto& b = s.blocks[(size_t) i];
        if (b.end() < firstShown || b.start > lastShown)
            continue;
        const auto r = juce::Rectangle<float> (xOf (b.start), (float) lane.getY() + 3.0f, xOf (b.end()) - xOf (b.start), (float) lane.getHeight() - 6.0f)
                           .reduced (1.0f, 0.0f);
        const auto colour = b.muted ? juce::Colour (0xff5a5559) : song::colourOf (b.part);
        const auto picked = i == chosen || std::find (also.begin(), also.end(), i) != also.end();
        g.setColour (colour.withAlpha (0.28f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (colour.withAlpha (0.8f));
        for (auto repeat = 0.0; repeat < b.length - 1.0e-9; repeat += b.loopLength)
        {
            if (repeat > 0.0)
            {
                g.setColour (colour.withAlpha (0.35f));
                g.drawVerticalLine (juce::roundToInt (xOf (b.start + repeat)), r.getY() + 16.0f, r.getBottom());
                g.setColour (colour.withAlpha (0.8f));
            }
            for (const auto& h : b.hits)
            {
                if (repeat + h.beat >= b.length - 1.0e-9)
                    break;
                const auto part = juce::jmax (0, grooves::drumPartOf (h.slot));
                const auto y = r.getBottom() - 4.0f - (r.getHeight() - 22.0f) * (float) part / (float) (grooves::numDrumParts - 1);
                if (picked && highlight != 0)
                {
                    // 0.46.0: EDIT PLAY STYLE's chosen instruments lit, the rest faint.
                    const auto lit = (highlight & song::slotBit (h.slot)) != 0;
                    g.setColour (lit ? ParagonColours::text : colour.withAlpha (0.3f));
                    g.fillRect (xOf (b.start + repeat + h.beat), y - (lit ? 3.0f : 2.0f), lit ? 3.0f : 2.0f, lit ? 6.0f : 4.0f);
                    continue;
                }
                g.fillRect (xOf (b.start + repeat + h.beat), y - 2.0f, 2.0f, 4.0f);
            }
        }
        g.setColour (picked ? ParagonColours::text : colour);
        g.drawRoundedRectangle (r, 4.0f, picked ? 2.0f : 1.0f);
        // 0.46.0: the small arrow (EDIT MIDI), pointing down while it's open on this block.
        const auto arrow = arrowOf (i);
        if (r.getWidth() > 30.0f)
        {
            juce::Path a;
            const auto c = arrow.getCentre();
            if (picked && highlight != 0)
                a.addTriangle (c.x - 4.0f, c.y - 2.5f, c.x + 4.0f, c.y - 2.5f, c.x, c.y + 3.0f);
            else
                a.addTriangle (c.x - 2.5f, c.y - 4.0f, c.x - 2.5f, c.y + 4.0f, c.x + 3.0f, c.y);
            g.setColour (picked ? ParagonColours::text : colour.withAlpha (0.9f));
            g.fillPath (a);
        }
        g.setColour (b.muted ? ParagonColours::textDim : ParagonColours::text);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ((b.muted ? "MUTED  " : "") + b.name, r.reduced (5.0f, 2.0f).removeFromTop (14.0f).withTrimmedLeft (r.getWidth() > 30.0f ? 12.0f : 0.0f),
                    juce::Justification::centredLeft, true);
    }

    // A block being moved or lengthened: where it would go.
    if (drag != Drag::none && chosen >= 0 && chosen < (int) s.blocks.size())
    {
        const auto& b = s.blocks[(size_t) chosen];
        const auto from = drag == Drag::move ? s.snap (dragBeat) : b.start;
        auto trial = s;
        trial.resize (chosen, dragBeat - b.start);
        const auto to = drag == Drag::move ? from + b.length : b.start + trial.blocks[(size_t) chosen].length;
        ParagonColours::setFill (g, ParagonColours::accent, getLocalBounds());
        g.drawRoundedRectangle ({ xOf (from), (float) lane.getY() + 1.0f, xOf (to) - xOf (from), (float) lane.getHeight() - 2.0f }, 4.0f, 2.0f);
    }
    // A groove or a file over the lane: where it would go.
    if (dropBeat >= 0.0)
    {
        auto trial = s;
        song::Block probe;
        probe.length = s.beatsPerBarAt (dropBeat);
        const auto at = trial.blocks[(size_t) trial.place (probe, dropBeat)].start;
        ParagonColours::setFill (g, ParagonColours::accent, getLocalBounds());
        g.fillRect (xOf (at) - 1.0f, (float) lane.getY(), 3.0f, (float) lane.getHeight());
    }

    // TEMPO: the blocks dimmed under the song's tempo line (its changes as handles, their tempos by them; a glide
    // sloping to the next). TIME: the blocks dimmed.
    if (view != View::blocks)
    {
        g.setColour (juce::Colour (0xff0d0a0e).withAlpha (0.6f));
        g.fillRoundedRectangle (lane.toFloat(), 4.0f);
    }
    if (view == View::tempo)
    {
        const auto& t = tempoDraft.has_value() ? *tempoDraft : s;
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        if (t.tempos.empty())
        {
            g.setColour (ParagonColours::textDim);
            const auto y = (float) lane.getCentreY();
            const float dashes[] = { 4.0f, 4.0f };
            g.drawDashedLine ({ (float) lane.getX(), y, (float) lane.getRight(), y }, dashes, 2, 1.0f);
            g.drawText ("THE DAW'S TEMPO  (double-click to add a tempo change)", lane.withTrimmedLeft (8).withHeight (lane.getHeight() / 2 - 2),
                        juce::Justification::bottomLeft, false);
        }
        else
        {
            juce::Path line;
            line.startNewSubPath ((float) lane.getX(), pointOf ({ 0.0, t.tempos.front().bpm }).y);
            for (size_t i = 0; i < t.tempos.size(); ++i)
            {
                const auto p = pointOf (t.tempos[i]);
                line.lineTo (p.x, line.getCurrentPosition().y);   // steady up to it (a step, or the glide's end)
                line.lineTo (p);
                if (t.tempos[i].ramp && i + 1 < t.tempos.size())
                    line.lineTo (pointOf (t.tempos[i + 1]));
            }
            line.lineTo ((float) lane.getRight(), line.getCurrentPosition().y);
            ParagonColours::setFill (g, ParagonColours::accent, getLocalBounds());
            g.strokePath (line, juce::PathStrokeType (2.0f));
            for (size_t i = 0; i < t.tempos.size(); ++i)
            {
                const auto p = pointOf (t.tempos[i]);
                ParagonColours::setFill (g, (int) i == dragTempo ? ParagonColours::glow : ParagonColours::accent, getLocalBounds());
                g.fillEllipse (p.x - 5.0f, p.y - 5.0f, 10.0f, 10.0f);
                g.setColour (ParagonColours::text);
                g.drawText (juce::String (juce::roundToInt (t.tempos[i].bpm)) + (t.tempos[i].ramp ? " >" : ""), juce::roundToInt (p.x) + 7,
                            juce::roundToInt (p.y) - 16, 60, 14, juce::Justification::centredLeft, false);
            }
        }
    }

    // RECORD armed: the lane framed red.
    if (processor.isSongRecording())
    {
        g.setColour (ParagonColours::meterRed);
        g.drawRoundedRectangle (lane.toFloat().reduced (1.0f), 4.0f, 2.0f);
    }

    // THE LOOP AREA (0.44.0): a band on the bar numbers (lit while on) and a faint wash over the lane; a drag's draft.
    {
        const auto& range = loopDraft.has_value() ? *loopDraft : std::make_pair (s.loopStart, s.loopEnd);
        if (range.second > range.first + 1.0e-9)
        {
            const auto on = loopDraft.has_value() || s.loopOn;
            const auto x0 = xOf (range.first), x1 = xOf (range.second);
            ParagonColours::setFill (g, ParagonColours::accent.withAlpha (on ? 0.45f : 0.15f), getLocalBounds());
            g.fillRect (juce::Rectangle<float> (x0, (float) ruler.getY() + 1.0f, x1 - x0, (float) ruler.getHeight() - 2.0f));
            if (on)
            {
                ParagonColours::setFill (g, ParagonColours::accent.withAlpha (0.07f), getLocalBounds());
                g.fillRect (juce::Rectangle<float> (x0, (float) lane.getY(), x1 - x0, (float) lane.getHeight()));
                ParagonColours::setFill (g, ParagonColours::accent.withAlpha (0.7f), getLocalBounds());
                g.drawVerticalLine (juce::roundToInt (x0), (float) ruler.getY(), (float) lane.getBottom());
                g.drawVerticalLine (juce::roundToInt (x1), (float) ruler.getY(), (float) lane.getBottom());
            }
        }
    }

    // THE SELECT BOX (0.64.0).
    if (drag == Drag::lasso && lassoFrom.getDistanceFrom (lassoTo) >= 3.0f)
    {
        const auto box = juce::Rectangle<float> (lassoFrom, lassoTo).getIntersection (lane.toFloat());
        ParagonColours::setFill (g, ParagonColours::accent.withAlpha (0.12f), getLocalBounds());
        g.fillRect (box);
        ParagonColours::setFill (g, ParagonColours::accent.withAlpha (0.8f), getLocalBounds());
        g.drawRect (box, 1.0f);
    }

    // THE CUT TOOL (0.63.0): where a click would cut, a line through the block with a mark on the bar numbers.
    if (cutting && cutHover >= 0.0)
    {
        // (Dashed and pearl white: not to be taken for the red playhead.)
        const auto x = xOf (cutHover);
        const float dashes[] = { 5.0f, 3.0f };
        g.setColour (ParagonColours::text);
        g.drawDashedLine (juce::Line<float> (x, (float) lane.getY() + 2.0f, x, (float) lane.getBottom() - 2.0f), dashes, 2, 2.0f);
        juce::Path tick;
        tick.addTriangle (x, (float) ruler.getBottom() - 1.0f, x - 4.0f, (float) ruler.getBottom() - 8.0f, x + 4.0f, (float) ruler.getBottom() - 8.0f);
        g.fillPath (tick);
    }

    // PLAY's start (a mark on the bar numbers) and where the song is playing.
    ParagonColours::setFill (g, ParagonColours::accent, getLocalBounds());
    const auto sx = xOf (startBeat);
    juce::Path mark;
    mark.addTriangle (sx, (float) ruler.getBottom(), sx - 5.0f, (float) ruler.getY() + 3.0f, sx + 5.0f, (float) ruler.getY() + 3.0f);
    g.fillPath (mark);
    if (const auto at = processor.getSongPlayhead(); at >= 0.0 && at <= shown)   // (0.82.0: the DAW's, FOLLOW DAW on)
    {
        g.setColour (ParagonColours::glow);
        g.fillRect (xOf (at) - 0.75f, (float) ruler.getY(), 1.5f, (float) (lane.getBottom() - ruler.getY()));
    }
}

//==============================================================================
void SongTrack::syncButtons()
{
    // LOOP and CLICK as the song has them (undo, a project loaded).
    loop.setToggleState (processor.getSong().hasLoop(), juce::dontSendNotification);
    const auto clickText = juce::String ("CLICK: ") + (processor.getSong().click == song::Song::Click::off ? "OFF"
                                                     : processor.getSong().click == song::Song::Click::always ? "ON" : "REC");
    if (click.getButtonText() != clickText)
        click.setButtonText (clickText);
    click.setToggleState (processor.getSong().click != song::Song::Click::off, juce::dontSendNotification);
}

void SongTrack::setLoop (double fromBeat, double toBeat)
{
    edit ([&] (song::Song& s)
    {
        s.loopStart = s.snap (juce::jmax (0.0, fromBeat));
        s.loopEnd = juce::jmax (s.snap (toBeat), s.loopStart + s.beatsPerBarAt (s.loopStart));
        s.loopOn = true;
    });
    startBeat = processor.getSong().loopStart;   // PLAY starts at the loop
    repaint();
}

void SongTrack::toggleLoop()
{
    const auto& s = processor.getSong();
    if (s.loopEnd <= s.loopStart + 1.0e-9)
    {
        // None set yet: the chosen block's bars, else four bars from PLAY's start.
        if (chosen >= 0 && chosen < (int) s.blocks.size())
            setLoop (s.blocks[(size_t) chosen].start, s.blocks[(size_t) chosen].end());
        else
            setLoop (startBeat, startBeat + 4.0 * s.beatsPerBarAt (startBeat));
        return;
    }
    const auto on = ! s.loopOn;
    edit ([on] (song::Song& song) { song.loopOn = on; });
    repaint();
}

juce::PopupMenu SongTrack::clickMenu()
{
    juce::PopupMenu menu;
    const auto now = processor.getSong().click;
    const auto set = [this] (song::Song::Click c) { edit ([c] (song::Song& s) { s.click = c; }); };
    menu.addSectionHeader ("THE CLICK");
    menu.addItem ("Off", true, now == song::Song::Click::off, [set] { set (song::Song::Click::off); });
    menu.addItem ("While Recording", true, now == song::Song::Click::recording, [set] { set (song::Song::Click::recording); });
    menu.addItem ("Always (while the song plays)", true, now == song::Song::Click::always, [set] { set (song::Song::Click::always); });
    menu.addSeparator();
    const auto countIn = processor.getSong().countIn;
    menu.addItem ("Count In One Bar Before Recording", true, countIn, [this, countIn]
    {
        edit ([countIn] (song::Song& s) { s.countIn = ! countIn; });
    });
    return menu;
}

juce::PopupMenu SongTrack::rulerMenu (double atBeat)
{
    juce::PopupMenu menu;
    const auto& s = processor.getSong();
    const auto has = s.loopEnd > s.loopStart + 1.0e-9;
    menu.addSectionHeader ("THE LOOP AREA");
    menu.addItem ("Loop", has, s.loopOn, [this] { toggleLoop(); });
    const auto block = s.blockAt (atBeat);
    menu.addItem ("Loop This Block", block >= 0, false, [this, block]
    {
        const auto& song = processor.getSong();
        if (block >= 0 && block < (int) song.blocks.size())
            setLoop (song.blocks[(size_t) block].start, song.blocks[(size_t) block].end());
    });
    menu.addItem ("Clear the Loop Area", has, false, [this]
    {
        edit ([] (song::Song& song) { song.loopOn = false; song.loopStart = song.loopEnd = 0.0; });
        repaint();
    });
    menu.addSeparator();
    menu.addItem ("PLAY From Here", [this, atBeat]
    {
        startBeat = processor.getSong().snap (atBeat);
        if (processor.isSongPlaying())
            processor.playSong (startBeat);
        repaint();
    });
    return menu;
}

bool SongTrack::nearRightEdge (int block, juce::Point<float> p) const
{
    const auto& s = processor.getSong();
    return block >= 0 && block < (int) s.blocks.size() && std::abs (p.x - xOf (s.blocks[(size_t) block].end())) <= 6.0f;
}

void SongTrack::edit (const std::function<void (song::Song&)>& f)
{
    auto s = processor.getSong();
    f (s);
    processor.setSong (std::move (s));
}

void SongTrack::setCutting (bool on)
{
    cutting = on;
    cutTool.setToggleState (on, juce::dontSendNotification);
    cutHover = -1.0;
    drag = Drag::none;
    setMouseCursor (juce::MouseCursor::NormalCursor);
    if (on)
        showNote ("CUT: click a block where it should be cut (on bar lines; hold ALT for beats). 1, ESCAPE or CUT to stop.", 6.0);
    repaint();
}

double SongTrack::cutPointAt (float x, bool onBeats) const
{
    if (view != View::blocks)
        return -1.0;
    const auto& s = processor.getSong();
    const auto beat = beatAt (x);
    const auto block = s.blockAt (beat);
    if (block < 0)
        return -1.0;
    const auto& b = s.blocks[(size_t) block];
    const auto cut = onBeats ? std::round (beat) : s.snap (beat);
    return cut > b.start + 1.0e-9 && cut < b.end() - 1.0e-9 ? cut : -1.0;
}

void SongTrack::mouseExit (const juce::MouseEvent&)
{
    if (cutHover >= 0.0)
    {
        cutHover = -1.0;
        repaint();
    }
}

void SongTrack::mouseMove (const juce::MouseEvent& e)
{
    if (cutting)
    {
        // THE CUT TOOL: the line where a click would cut.
        const auto at = lane.contains (e.getPosition()) ? cutPointAt (e.position.x, e.mods.isAltDown()) : -1.0;
        setMouseCursor (at >= 0.0 ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor);
        if (! juce::exactlyEqual (at, cutHover))
        {
            cutHover = at;
            repaint();
        }
        return;
    }
    const auto& s = processor.getSong();
    auto block = s.blockAt (beatAt (e.position.x));
    // Just past a block's end counts too (its edge is grabbed from either side).
    if (block < 0)
        block = s.blockAt (beatAt (e.position.x - 6.0f));
    setMouseCursor (lane.contains (e.getPosition()) && nearRightEdge (block, e.position) ? juce::MouseCursor::LeftRightResizeCursor
                                                                                       : juce::MouseCursor::NormalCursor);
}

void SongTrack::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto& s = processor.getSong();
    if (ruler.contains (e.getPosition()))
    {
        // 0.44.0: right-click: the loop's menu; a drag: the loop area (set on release); a click: PLAY's start.
        if (e.mods.isPopupMenu())
        {
            rulerMenu (beatAt (e.position.x)).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
            return;
        }
        rulerFrom = beatAt (e.position.x);
        loopDraft.reset();
        return;
    }
    if (! lane.contains (e.getPosition()))
        return;
    if (view == View::tempo)
    {
        // A tempo change: dragged, or its menu.
        if (const auto index = tempoAt (e.position); index >= 0)
        {
            if (e.mods.isPopupMenu())
                tempoMenu (index).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
            else
            {
                dragTempo = index;
                tempoDraft = s;
            }
        }
        return;
    }
    if (view == View::time)
    {
        if (e.mods.isPopupMenu())
            meterMenu (beatAt (e.position.x)).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }
    if (cutting && ! e.mods.isPopupMenu())
    {
        // THE CUT TOOL (0.63.0): the block under the click cut there (one undo step); the second half chosen.
        const auto block = s.blockAt (beatAt (e.position.x));
        const auto at = cutPointAt (e.position.x, e.mods.isAltDown());
        if (block >= 0 && at >= 0.0)
        {
            auto made = -1;
            edit ([&] (song::Song& song) { made = song.splitAt (block, at); });
            chosen = made;
            also.clear();
            cutHover = -1.0;
            if (onSelectionChanged != nullptr)
                onSelectionChanged();
        }
        repaint();
        return;
    }
    auto block = s.blockAt (beatAt (e.position.x));
    if (block < 0 && nearRightEdge (s.blockAt (beatAt (e.position.x - 6.0f)), e.position))
        block = s.blockAt (beatAt (e.position.x - 6.0f));
    if (block >= 0 && ! e.mods.isPopupMenu() && arrowOf (block).expanded (3.0f).contains (e.position) && onArrow != nullptr)
    {
        // 0.46.0: the block's small arrow: EDIT MIDI opened on it (or closed).
        chosen = block;
        also.clear();
        repaint();
        if (onSelectionChanged != nullptr)
            onSelectionChanged();
        onArrow (block);
        return;
    }
    const auto adding = e.mods.isShiftDown() || e.mods.isCommandDown();
    if (block >= 0 && adding && ! e.mods.isPopupMenu() && chosen >= 0 && block != chosen)
    {
        // SHIFT- or CTRL-click (0.46.0 while EDIT PLAY STYLE was open; 0.64.0 always): this block added (or taken away).
        if (const auto it = std::find (also.begin(), also.end(), block); it != also.end())
            also.erase (it);
        else
            also.push_back (block);
        repaint();
        if (onSelectionChanged != nullptr)
            onSelectionChanged();
        return;
    }
    if (block < 0 && ! e.mods.isPopupMenu() && view == View::blocks)
    {
        // 0.64.0: THE SELECT BOX from here (CTRL / SHIFT: added to what's chosen).
        lassoKept = adding ? getSelection() : std::vector<int> {};
        lassoFrom = lassoTo = e.position;
        drag = Drag::lasso;
        if (! adding && (chosen >= 0 || ! also.empty()))
        {
            chosen = -1;
            also.clear();
            if (onSelectionChanged != nullptr)
                onSelectionChanged();
        }
        repaint();
        return;
    }
    // On one of several chosen: they stay chosen (to drag out together, or their menu).
    const auto selection = getSelection();
    const auto inSelection = block >= 0 && selection.size() > 1 && std::find (selection.begin(), selection.end(), block) != selection.end();
    if (inSelection)
    {
        chosen = block;
        also.clear();
        for (const auto b : selection)
            if (b != block)
                also.push_back (b);
    }
    else
    {
        const auto selectionChanged = block != chosen || ! also.empty();
        chosen = block;
        also.clear();
        if (selectionChanged && onSelectionChanged != nullptr)
            onSelectionChanged();
    }
    repaint();
    if (block < 0)
        return;
    if (e.mods.isPopupMenu())
    {
        if (inSelection)
            menuForChosen().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        else
            showMenuFor (block, beatAt (e.position.x));
        return;
    }
    const auto& b = s.blocks[(size_t) block];
    drag = nearRightEdge (block, e.position) ? Drag::resize : Drag::move;
    grabOffset = beatAt (e.position.x) - b.start;
    dragBeat = drag == Drag::move ? b.start : b.end();
}

void SongTrack::mouseDrag (const juce::MouseEvent& e)
{
    if (rulerFrom >= 0.0)
    {
        if (e.getDistanceFromDragStart() >= 4)
        {
            const auto& s = processor.getSong();
            const auto a = juce::jmin (rulerFrom, beatAt (e.position.x)), b = juce::jmax (rulerFrom, beatAt (e.position.x));
            auto from = s.snap (a), to = s.snap (b);
            if (to <= from + 1.0e-9)
                to = from + s.beatsPerBarAt (from);
            loopDraft = std::make_pair (from, to);
            repaint();
        }
        return;
    }
    if (dragTempo >= 0 && tempoDraft.has_value())
    {
        // To the beat nearest, a whole BPM (between its neighbours: it can't pass them).
        *tempoDraft = processor.getSong();
        tempoDraft->moveTempo (dragTempo, std::round (beatAt (e.position.x)), std::round (bpmAtY (e.position.y)));
        repaint();
        return;
    }
    if (drag == Drag::lasso)
    {
        // THE SELECT BOX: every block it reaches across (the blocks fill the lane's height).
        lassoTo = e.position;
        const auto a = beatAt (juce::jmin (lassoFrom.x, lassoTo.x)), b = beatAt (juce::jmax (lassoFrom.x, lassoTo.x));
        std::vector<int> picked = lassoKept;
        const auto& s = processor.getSong();
        if (e.getDistanceFromDragStart() >= 3)
            for (int i = 0; i < (int) s.blocks.size(); ++i)
                if (s.blocks[(size_t) i].start < b && s.blocks[(size_t) i].end() > a
                    && std::find (picked.begin(), picked.end(), i) == picked.end())
                    picked.push_back (i);
        std::sort (picked.begin(), picked.end());
        chosen = picked.empty() ? -1 : picked.front();
        also.assign (picked.size() > 1 ? picked.begin() + 1 : picked.end(), picked.end());
        repaint();
        return;
    }
    if (drag == Drag::none || e.getDistanceFromDragStart() < 3)
        return;
    if (drag == Drag::move && (e.position.y < (float) ruler.getY() - 6.0f || e.position.y > (float) getHeight() + 6.0f
                               || e.position.x < -6.0f || e.position.x > (float) getWidth() + 6.0f))
    {
        // 0.64.0: off the strip: the block (and the others chosen with it) as MIDI, to drop on FIND SIMILAR or a DAW track.
        drag = Drag::none;
        dragBlocksOut (getSelection());
        repaint();
        return;
    }
    dragBeat = drag == Drag::move ? beatAt (e.position.x) - grabOffset : beatAt (e.position.x);
    repaint();
}

std::vector<int> SongTrack::blocksIn (const juce::String& description)
{
    std::vector<int> out;
    if (! description.startsWith (blocksPrefix))
        return out;
    juce::StringArray parts;
    parts.addTokens (description.fromFirstOccurrenceOf (blocksPrefix, false, false), ",", "");
    for (const auto& p : parts)
        if (p.trim().containsOnly ("0123456789") && p.trim().isNotEmpty())
            out.push_back (p.trim().getIntValue());
    return out;
}

void SongTrack::dragBlocksOut (std::vector<int> blocks)
{
    std::sort (blocks.begin(), blocks.end());
    if (blocks.empty())
        return;
    juce::StringArray ids;
    for (const auto b : blocks)
        ids.add (juce::String (b));
    auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this);
    if (container == nullptr)
        return;
    // The picture under the mouse: the blocks' names on a small tag.
    const auto& s = processor.getSong();
    const auto label = blocks.size() == 1 && blocks[0] < (int) s.blocks.size() ? s.blocks[(size_t) blocks[0]].name
                                                                            : juce::String ((int) blocks.size()) + " BLOCKS";
    juce::Image tag (juce::Image::ARGB, 160, 26, true);
    {
        juce::Graphics g (tag);
        ParagonColours::setFill (g, ParagonColours::accent.withAlpha (0.85f), getLocalBounds());
        g.fillRoundedRectangle (tag.getBounds().toFloat().reduced (1.0f), 4.0f);
        g.setColour (ParagonColours::text);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText ("MIDI: " + label, tag.getBounds().reduced (6, 0), juce::Justification::centredLeft, true);
    }
    container->startDragging (juce::String (blocksPrefix) + ids.joinIntoString (","), this, juce::ScaledImage (tag), true);
}

bool SongTrack::copyChosen()
{
    auto blocks = getSelection();
    if (blocks.empty())
        return false;
    // One block on the clipboard (as the menu's Copy): the first of those chosen.
    processor.setSongClipboard (processor.getSong().blocks[(size_t) *std::min_element (blocks.begin(), blocks.end())]);
    return true;
}

void SongTrack::copyDrums (const song::Block& from, song::SlotMask drums)
{
    auto copy = from;
    song::removeDrums (copy, song::allSlots & ~drums);
    processor.setSongClipboard (std::move (copy), drums);
}

bool SongTrack::pasteClipboard()
{
    const auto& clip = processor.getSongClipboard();
    if (! clip.has_value())
        return false;
    // 0.82.0: some drums copied (COPY DRUMS): onto every chosen block, in place of theirs (one undo step).
    if (const auto drums = processor.getSongClipboardDrums(); drums != song::allSlots && ! getSelection().empty())
    {
        const auto blocks = getSelection();
        const auto copied = *clip;
        edit ([&] (song::Song& s)
        {
            for (const auto b : blocks)
                if (b >= 0 && b < (int) s.blocks.size())
                    song::pasteDrums (s.blocks[(size_t) b], copied, drums);
        });
        return true;
    }
    // After the chosen block (the last of those chosen), as the menu's Paste After; nothing chosen: at the song's end.
    auto blocks = getSelection();
    const auto& song = processor.getSong();
    const auto at = blocks.empty() ? song.endBeat() : song.blocks[(size_t) *std::max_element (blocks.begin(), blocks.end())].end();
    auto block = *clip;
    also.clear();
    edit ([&] (song::Song& s) { chosen = s.place (std::move (block), at); });
    if (onSelectionChanged != nullptr)
        onSelectionChanged();
    return true;
}

bool SongTrack::duplicateChosen()
{
    auto blocks = getSelection();
    if (blocks.empty())
        return false;
    std::sort (blocks.begin(), blocks.end());
    // The chosen blocks again right after the last of them, gaps between them kept; the copies chosen.
    std::vector<int> made;
    edit ([&] (song::Song& s)
    {
        if (blocks.size() == 1)
        {
            made.push_back (s.duplicate (blocks.front()));
            return;
        }
        const auto from = s.blocks[(size_t) blocks.front()].start;
        auto to = from;
        for (const auto b : blocks)
            to = juce::jmax (to, s.blocks[(size_t) b].end());
        std::vector<song::Block> copies;
        for (const auto b : blocks)
            copies.push_back (s.blocks[(size_t) b]);
        std::vector<double> starts;
        for (auto& copy : copies)
        {
            const auto at = to + (copy.start - from);
            starts.push_back (at);
            s.place (std::move (copy), at);
        }
        for (const auto at : starts)
            for (int i = 0; i < (int) s.blocks.size(); ++i)
                if (std::abs (s.blocks[(size_t) i].start - at) < 1.0e-9)
                    made.push_back (i);
    });
    made.erase (std::remove (made.begin(), made.end(), -1), made.end());
    setSelection (made);
    if (onSelectionChanged != nullptr)
        onSelectionChanged();
    return true;
}

void SongTrack::removeChosen()
{
    auto blocks = getSelection();
    std::sort (blocks.begin(), blocks.end(), std::greater<int>());
    chosen = -1;
    also.clear();
    edit ([&] (song::Song& s) { for (const auto b : blocks) s.remove (b); });
    if (onSelectionChanged != nullptr)
        onSelectionChanged();
}

juce::PopupMenu SongTrack::menuForChosen()
{
    juce::PopupMenu menu;
    auto blocks = getSelection();
    std::sort (blocks.begin(), blocks.end());
    const auto& s = processor.getSong();
    blocks.erase (std::remove_if (blocks.begin(), blocks.end(), [&s] (int b) { return b < 0 || b >= (int) s.blocks.size(); }), blocks.end());
    if (blocks.empty())
        return menu;
    menu.addSectionHeader (juce::String ((int) blocks.size()) + " BLOCKS CHOSEN");
    const auto anyPlaying = std::any_of (blocks.begin(), blocks.end(), [&s] (int b) { return ! s.blocks[(size_t) b].muted; });
    menu.addItem (anyPlaying ? "Mute Them" : "Unmute Them", [this, blocks, anyPlaying]
    {
        edit ([&] (song::Song& song) { for (const auto b : blocks) song.blocks[(size_t) b].muted = anyPlaying; });
    });
    const auto first = blocks.front(), last = blocks.back();
    menu.addItem ("Merge Them" + juce::String (last - first + 1 > (int) blocks.size() ? " (and the blocks between)" : ""),
                  last > first, false, [this, first, last]
    {
        edit ([&] (song::Song& song) { for (int k = first; k < last; ++k) song.mergeWithNext (first); });
        chosen = first;
        also.clear();
        if (onSelectionChanged != nullptr)
            onSelectionChanged();
    });
    menu.addItem ("Remove Them", [this] { removeChosen(); });
    menu.addItem ("Loop Them", [this, first, last]
    {
        const auto& song = processor.getSong();
        if (last < (int) song.blocks.size())
            setLoop (song.blocks[(size_t) first].start, song.blocks[(size_t) last].end());
    });
    juce::PopupMenu parts;
    for (int k = 0; k < grooves::partNames.size(); ++k)
    {
        juce::PopupMenu::Item item (grooves::partNames[k]);
        item.colour = song::colourOf ((grooves::Part) k);
        item.action = [this, blocks, k] { edit ([&] (song::Song& song) { for (const auto b : blocks) song.blocks[(size_t) b].part = (grooves::Part) k; }); };
        parts.addItem (item);
    }
    menu.addSubMenu ("Song Part", parts);
    juce::PopupMenu grid;
    for (int q = 0; q < grooves::quantizeNames.size(); ++q)
        grid.addItem (grooves::quantizeNames[q], [this, blocks, q]
        {
            edit ([&] (song::Song& song) { for (const auto b : blocks) song::quantize (song.blocks[(size_t) b], grooves::gridOf (q)); });
        });
    menu.addSubMenu ("Quantize", grid);
    juce::PopupMenu velocity;
    for (const auto percent : { 50, 75, 90, 110, 125, 150 })
        velocity.addItem (juce::String (percent) + "%", [this, blocks, percent]
        {
            edit ([&] (song::Song& song) { for (const auto b : blocks) song::scaleVelocity (song.blocks[(size_t) b], (float) percent / 100.0f); });
        });
    menu.addSubMenu ("Velocity", velocity);
    return menu;
}

void SongTrack::mouseUp (const juce::MouseEvent& e)
{
    if (rulerFrom >= 0.0)
    {
        const auto from = rulerFrom;
        rulerFrom = -1.0;
        if (auto draft = std::move (loopDraft); draft.has_value())
        {
            loopDraft.reset();
            setLoop (draft->first, draft->second);
        }
        else
        {
            startBeat = processor.getSong().snap (from);
            if (processor.isSongPlaying())
                processor.playSong (startBeat);
        }
        repaint();
        return;
    }
    if (dragTempo >= 0)
    {
        auto draft = std::move (tempoDraft);
        tempoDraft.reset();
        dragTempo = -1;
        if (draft.has_value() && e.getDistanceFromDragStart() >= 2 && ! (*draft == processor.getSong()))
            processor.setSong (std::move (*draft));
        repaint();
        return;
    }
    const auto was = drag;
    drag = Drag::none;
    if (was == Drag::lasso)
    {
        lassoKept.clear();
        if (onSelectionChanged != nullptr)
            onSelectionChanged();
        repaint();
        return;
    }
    if (was == Drag::none || e.getDistanceFromDragStart() < 3 || chosen < 0)
    {
        repaint();
        return;
    }
    const auto index = chosen;
    const auto to = dragBeat;
    if (was == Drag::move)
        edit ([&] (song::Song& s) { chosen = s.move (index, to); });
    else
        edit ([&] (song::Song& s) { s.resize (index, to - s.blocks[(size_t) index].start); });
    repaint();
}

// PLAY's click, and (0.66.0) the space bar over the GRID EDITOR: stop the song, or play it from PLAY's start.
void SongTrack::togglePlay()
{
    if (processor.isSongPlaying())
        processor.stopSong();
    else
    {
        // 0.82.0: FOLLOW DAW on: from where the DAW's playhead stands.
        if (const auto cursor = processor.getDawCursor(); processor.getSong().playsWithDaw() && cursor >= 0.0 && processor.getSongPosition() < 0.0)
            startBeat = cursor;
        processor.playSong (startBeat);
        if (processor.isSongRecording() && processor.getSong().countIn)
            showNote ("COUNT-IN: one bar of clicks, then the song plays and records.", 3.0);
    }
}

bool SongTrack::keyPressed (const juce::KeyPress& key)
{
    // 0.80.0: CTRL (CMD on a Mac) + C copies, + V pastes, + D duplicates, as in the DAW.
    if (const auto m = key.getModifiers(); m.isCommandDown() && ! m.isShiftDown() && ! m.isAltDown())
    {
        const auto c = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) key.getKeyCode());
        if (c == 'C')
            return copyChosen();
        if (c == 'V')
            return pasteClipboard();
        if (c == 'D')
            return duplicateChosen();
    }
    // 0.63.0: C: the CUT tool on / off; ESCAPE: off.
    if (key == juce::KeyPress::escapeKey && cutting)
    {
        setCutting (false);
        return true;
    }
    if (! key.getModifiers().isAnyModifierKeyDown()
        && juce::CharacterFunctions::toLowerCase (key.getTextCharacter() != 0 ? key.getTextCharacter() : (juce::juce_wchar) key.getKeyCode()) == 'c')
    {
        setCutting (! cutting);
        return true;
    }
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && ! getSelection().empty())
    {
        removeChosen();   // (0.64.0: every block chosen)
        return true;
    }
    // 0.68.0: G zooms out, H in (as the GRID EDITOR and DAWs' editors), about the middle of what's shown.
    if (! key.getModifiers().isAnyModifierKeyDown())
    {
        const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter() != 0 ? key.getTextCharacter() : (juce::juce_wchar) key.getKeyCode());
        if (c == 'g' || c == 'h')
        {
            setBarsShown (barsShown * (c == 'h' ? 1.0 / 1.5 : 1.5));
            return true;
        }
    }
    // 0.64.0: 1 the pointer, 3 the CUT tool, as in the DAW.
    if (! key.getModifiers().isAnyModifierKeyDown() && (key.getTextCharacter() == '1' || key.getTextCharacter() == '3'
                                                       || key.getKeyCode() == '1' || key.getKeyCode() == '3'))
    {
        setCutting (key.getTextCharacter() == '3' || key.getKeyCode() == '3');
        return true;
    }
    // 0.46.0: P: EDIT PLAY STYLE on the chosen block; E: the GRID EDITOR.
    if (chosen >= 0 && chosen < (int) processor.getSong().blocks.size() && ! key.getModifiers().isAnyModifierKeyDown())
    {
        const auto typed = key.getTextCharacter() != 0 ? key.getTextCharacter() : (juce::juce_wchar) key.getKeyCode();
        const auto c = juce::CharacterFunctions::toLowerCase (typed);
        if (c == 'p' && onPlayStyle != nullptr)
        {
            onPlayStyle (chosen);
            return true;
        }
        if (c == 'e' && onEditBlock != nullptr)
        {
            onEditBlock (chosen);
            return true;
        }
    }
    return false;
}

std::vector<int> SongTrack::getSelection() const
{
    std::vector<int> out;
    const auto n = (int) processor.getSong().blocks.size();
    if (chosen >= 0 && chosen < n)
        out.push_back (chosen);
    for (const auto b : also)
        if (b >= 0 && b < n && std::find (out.begin(), out.end(), b) == out.end())
            out.push_back (b);
    return out;
}

void SongTrack::setSelection (std::vector<int> blocks)
{
    chosen = blocks.empty() ? -1 : blocks.front();
    also.assign (blocks.size() > 1 ? blocks.begin() + 1 : blocks.end(), blocks.end());
    repaint();
}

void SongTrack::setRecordingAllowed (bool allowed)
{
    if (! allowed && processor.isSongRecording())
        processor.setSongRecording (false);
    if (recordTip.isEmpty())
        recordTip = record.getTooltip();
    record.setEnabled (allowed);
    record.setTooltip (allowed ? recordTip : "Recording into the song waits while EDIT PLAY STYLE is open.");
}

juce::Rectangle<float> SongTrack::arrowOf (int block) const
{
    const auto& s = processor.getSong();
    if (block < 0 || block >= (int) s.blocks.size())
        return {};
    const auto& b = s.blocks[(size_t) block];
    return { xOf (b.start) + 4.0f, (float) lane.getY() + 6.0f, 10.0f, 10.0f };
}

juce::PopupMenu SongTrack::menuFor (int block, double atBeat)
{
    juce::PopupMenu menu;
    const auto& s = processor.getSong();
    if (block < 0 || block >= (int) s.blocks.size())
        return menu;
    const auto& b = s.blocks[(size_t) block];
    menu.addSectionHeader (b.name);
    menu.addItem ("Duplicate", [this, block] { edit ([&] (song::Song& song) { chosen = song.duplicate (block); }); });
    menu.addItem ("Remove", [this, block]
    {
        chosen = -1;
        edit ([block] (song::Song& song) { song.remove (block); });
    });
    menu.addItem ("Mute", true, b.muted, [this, block] { edit ([block] (song::Song& song) { song.blocks[(size_t) block].muted = ! song.blocks[(size_t) block].muted; }); });
    juce::PopupMenu parts;
    for (int k = 0; k < grooves::partNames.size(); ++k)
    {
        juce::PopupMenu::Item item (grooves::partNames[k]);
        item.colour = song::colourOf ((grooves::Part) k);
        item.isTicked = (int) b.part == k;
        item.action = [this, block, k] { edit ([block, k] (song::Song& song) { song.blocks[(size_t) block].part = (grooves::Part) k; }); };
        parts.addItem (item);
    }
    menu.addSubMenu ("Song Part", parts);
    // CHANGE TEMPO: the block's notes closer together or further apart (its length too, so the blocks after it move).
    juce::PopupMenu tempo;
    for (const auto f : { grooves::TempoFactor::half, grooves::TempoFactor::twoThirds, grooves::TempoFactor::threeHalves, grooves::TempoFactor::twice })
        tempo.addItem (grooves::tempoFactorNames[(int) f], [this, block, f]
        {
            edit ([block, f] (song::Song& song)
            {
                song::changeTempo (song.blocks[(size_t) block], f);
                song.resize (block, song.blocks[(size_t) block].length);   // to whole bars, the blocks after it moved along
            });
        });
    menu.addSubMenu ("Change Tempo", tempo);

    // EDITING INSIDE IT (0.9.0): its drums by GROOVE PARTS group (each with how many notes it has there).
    const auto partsMenu = [] (const song::Block& of, const std::function<void (song::SlotMask slots)>& act, bool withAll,
                               song::SlotMask all = song::allSlots, const juce::String& allName = "All Its Drums")
    {
        juce::PopupMenu m;
        std::array<int, grooves::numDrumParts> counts {};
        for (const auto& h : of.hits)
            if (const auto part = grooves::drumPartOf (h.slot); part >= 0)
                ++counts[(size_t) part];
        if (withAll)
            m.addItem (allName, ! of.hits.empty(), false, [act, all] { act (all); });
        for (int k = 0; k < grooves::numDrumParts; ++k)
            if (counts[(size_t) k] > 0)
                m.addItem (grooves::drumPartNames[k] + " (" + juce::String (counts[(size_t) k]) + ")", [act, k] { act (song::slotsOf (1u << k)); });
        return m;
    };
    menu.addSeparator();
    menu.addItem ("Loop This Block", [this, block]
    {
        const auto& song = processor.getSong();
        if (block < (int) song.blocks.size())
            setLoop (song.blocks[(size_t) block].start, song.blocks[(size_t) block].end());
    });
    // EDIT MIDI (0.46.0): EDIT PLAY STYLE or the GRID EDITOR (EDIT BLOCK until 0.46.0).
    juce::PopupMenu editMidi;
    editMidi.addItem ("Edit Play Style...", onPlayStyle != nullptr, false, [this, block] { if (onPlayStyle != nullptr) onPlayStyle (block); });
    editMidi.addItem ("Grid Editor...", onEditBlock != nullptr, false, [this, block] { if (onEditBlock != nullptr) onEditBlock (block); });
    menu.addSubMenu ("Edit MIDI", editMidi);
    menu.addItem ("Use with Song Creator", onUseWithCreator != nullptr && b.source.existsAsFile(), false,
                  [this, file = b.source] { onUseWithCreator (file); });
    menu.addItem ("Copy", [this, b] { processor.setSongClipboard (b); });
    // 0.82.0: only some of its drums (its kick, say), to paste onto another block in place of that block's.
    menu.addSubMenu ("Copy Drums", partsMenu (b, [this, b] (song::SlotMask slots) { copyDrums (b, slots); }, false), ! b.hits.empty());
    const auto& clip = processor.getSongClipboard();
    menu.addItem ("Paste After", clip.has_value(), false, [this, block]
    {
        if (const auto& c = processor.getSongClipboard())
            edit ([&] (song::Song& song) { chosen = song.place (*c, song.blocks[(size_t) block].end()); });
    });
    if (clip.has_value())
        menu.addSubMenu ("Paste Drums Onto It", partsMenu (*clip, [this, block] (song::SlotMask slots)
        {
            if (const auto& c = processor.getSongClipboard())
                edit ([&] (song::Song& song) { song::pasteDrums (song.blocks[(size_t) block], *c, slots); });
        }, true, processor.getSongClipboardDrums(),
           processor.getSongClipboardDrums() == song::allSlots ? juce::String ("All Its Drums") : juce::String ("All the Copied Drums")));
    else
        menu.addItem ("Paste Drums Onto It", false, false, nullptr);
    menu.addSubMenu ("Remove Drums", partsMenu (b, [this, block] (song::SlotMask slots)
    {
        edit ([&] (song::Song& song) { song::removeDrums (song.blocks[(size_t) block], slots); });
    }, false), ! b.hits.empty());
    juce::PopupMenu grid;
    for (int q = 0; q < grooves::quantizeNames.size(); ++q)
        grid.addItem (grooves::quantizeNames[q], [this, block, q] { edit ([&] (song::Song& song) { song::quantize (song.blocks[(size_t) block], grooves::gridOf (q)); }); });
    menu.addSubMenu ("Quantize", grid, ! b.hits.empty());
    juce::PopupMenu velocity;
    for (const auto percent : { 50, 75, 90, 110, 125, 150 })
        velocity.addItem (juce::String (percent) + "%", [this, block, percent]
        {
            edit ([&] (song::Song& song) { song::scaleVelocity (song.blocks[(size_t) block], (float) percent / 100.0f); });
        });
    menu.addSubMenu ("Velocity", velocity, ! b.hits.empty());
    const auto splitAt = atBeat >= 0.0 ? atBeat : b.start + b.length * 0.5;
    auto trial = s;
    menu.addItem ("Split Here", trial.split (block, splitAt) >= 0, false, [this, block, splitAt]
    {
        edit ([&] (song::Song& song) { song.split (block, splitAt); });
    });
    menu.addItem ("Merge With Next", block + 1 < (int) s.blocks.size(), false, [this, block]
    {
        edit ([&] (song::Song& song) { chosen = song.mergeWithNext (block); });
    });
    return menu;
}

void SongTrack::showMenuFor (int block, double atBeat)
{
    menuFor (block, atBeat).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void SongTrack::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! lane.contains (e.getPosition()))
        return;
    if (view == View::tempo)
    {
        // A tempo change on the nearest beat, at the tempo where it's clicked.
        if (tempoAt (e.position) < 0)
        {
            const auto beat = std::round (beatAt (e.position.x));
            const auto bpm = std::round (bpmAtY (e.position.y));
            edit ([beat, bpm] (song::Song& s) { s.addTempo (beat, bpm); });
        }
        return;
    }
    if (view == View::time)
    {
        meterMenu (beatAt (e.position.x)).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        return;
    }
    if (const auto block = processor.getSong().blockAt (beatAt (e.position.x)); block >= 0)
    {
        chosen = block;
        also.clear();
        // 0.46.0: whichever of EDIT PLAY STYLE and the GRID EDITOR was used last.
        if (onEditMidi != nullptr)
            onEditMidi (block);
        else if (onEditBlock != nullptr)
            onEditBlock (block);
    }
}

//==============================================================================
bool SongTrack::isInterestedInDragSource (const SourceDetails& details)
{
    const auto d = details.description.toString();
    return d.startsWith (groovePrefix) || d.startsWith (creatorPrefix);
}

void SongTrack::itemDragMove (const SourceDetails& details)
{
    dropBeat = lane.contains (details.localPosition) ? beatAt ((float) details.localPosition.x) : -1.0;
    repaint();
}

void SongTrack::itemDragExit (const SourceDetails&)
{
    dropBeat = -1.0;
    repaint();
}

void SongTrack::itemDropped (const SourceDetails& details)
{
    dropBeat = -1.0;
    const auto d = details.description.toString();
    const auto beat = beatAt ((float) details.localPosition.x);
    if (d.startsWith (creatorPrefix))
    {
        const auto f = juce::StringArray::fromTokens (d.fromFirstOccurrenceOf (creatorPrefix, false, false), ":", {});
        if (onCreatorDropped != nullptr && f.size() == 2)
            onCreatorDropped (f[0].getIntValue(), f[1].getIntValue(), beat);
    }
    else if (onGrooveDropped != nullptr)
        onGrooveDropped (d.fromFirstOccurrenceOf (groovePrefix, false, false).getIntValue(), beat);
    repaint();
}

bool SongTrack::isInterestedInFileDrag (const juce::StringArray& files)
{
    return std::any_of (files.begin(), files.end(), isMidiFile);
}

void SongTrack::fileDragMove (const juce::StringArray&, int x, int y)
{
    dropBeat = lane.contains (x, y) ? beatAt ((float) x) : -1.0;
    repaint();
}

void SongTrack::fileDragExit (const juce::StringArray&)
{
    dropBeat = -1.0;
    repaint();
}

void SongTrack::filesDropped (const juce::StringArray& files, int x, int)
{
    // Each MIDI file a block, one after another from the drop. 0.96.0: its notes read as any groove's are (its
    // folder's NOTE MAP if it's in a linked folder, else AUTOMATIC: worked out from the file; a file PR7-D wrote by
    // its mark), no longer through the kit's own map: the same file played other drums than in the GROOVES list.
    dropBeat = -1.0;
    auto beat = beatAt ((float) x);
    for (const auto& path : files)
        if (isMidiFile (path))
            if (const auto g = processor.readGroove (juce::File (path)))
            {
                const auto index = processor.addBlockToSong (song::blockFrom (*g, g->map), beat);
                chosen = index;
                beat = processor.getSong().blocks[(size_t) index].end();
            }
    repaint();
}

//==============================================================================
void SongTrack::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (chosen >= (int) processor.getSong().blocks.size())
        chosen = -1;
    syncScroll();
    updateStatus();
    repaint();
}

void SongTrack::timerCallback()
{
    // A note's time up: the usual line again. FOLLOW DAW as the song has it (undo, a project loaded).
    if (note.isNotEmpty() && juce::Time::getMillisecondCounterHiRes() >= noteUntil)
    {
        note.clear();
        updateStatus();
    }
    follow.setToggleState (processor.getSong().followDaw, juce::dontSendNotification);
    synced.setToggleState (processor.getSong().syncedToDaw, juce::dontSendNotification);
    syncLinked();
    syncButtons();
    // THE STUDIO LINK (0.83.0): a song laid out by PR7-S's composer just arrived.
    if (const auto loads = processor.getStudioLoads(); loads != seenStudioLoads)
    {
        if (seenStudioLoads >= 0)
            showNote ("The song from PR7-S's composer: edits here go back to PR7-S.", 6.0);
        seenStudioLoads = loads;
    }
    // RECORD: the notes played since, into the song (and REC as the processor has it).
    if (processor.isSongRecording() && processor.mergeRecordedNotes() > 0)
        updateStatus();
    if (record.getToggleState() != processor.isSongRecording())
    {
        record.setToggleState (processor.isSongRecording(), juce::dontSendNotification);
        repaint();   // the lane's red frame
    }
    // BOUNCE: how far; done: what it wrote.
    if (bounceThread != nullptr)
    {
        if (bounceThread->isThreadRunning())
            bounceNote = "BOUNCING... " + juce::String (juce::roundToInt (bounceThread->bouncer.progress.load() * 100.0f)) + "%";
        else
        {
            const auto files = bounceThread->files;
            bounceNote = files.isEmpty() ? "Bounce: " + bounceThread->bouncer.error
                                         : "Bounced " + juce::String (files.size()) + (files.size() == 1 ? " file" : " files") + " to "
                                               + files[0].getParentDirectory().getFullPathName();
            bounceThread.reset();
        }
        updateStatus();
    }
    play.setButtonText (processor.isSongPlaying() ? "STOP" : "PLAY");
    // 0.82.0: FOLLOW DAW on: PLAY's start is wherever the DAW's playhead stands (moved there in the DAW, stopped too).
    if (const auto cursor = processor.getDawCursor(); processor.getSong().playsWithDaw() && cursor >= 0.0 && ! processor.isSongPlaying()
                                                       && processor.getSongPosition() < 0.0 && std::abs (cursor - startBeat) > 1.0e-6)
    {
        startBeat = cursor;
        repaint();
    }
    if (const auto at = processor.getSongPlayhead(); at != shownPosition)
    {
        // 0.43.0: playing past the lane's end (or before its start): the next page of the song.
        if (at >= 0.0 && (at < viewStart || at >= viewStart + beatsShown()) && drag == Drag::none)
        {
            const auto bar = processor.getSong().beatsPerBar();
            setViewStart (std::floor (at / bar) * bar);
            shownPosition = at;
            return;
        }
        // 0.40.0: only the line's old and new places drawn again (the whole strip, every hit of every block, redrew 30
        // times a second while the song played).
        for (const auto beat : { shownPosition, at })
            if (beat >= 0.0)
                repaint (juce::Rectangle<int> ((int) std::floor (xOf (beat)) - 3, 0, 7, getHeight()));
        shownPosition = at;
    }
}

//==============================================================================
// TEMPO AND TIME (0.11.0)
namespace
{
    constexpr double lowestBpm = 40.0, highestBpm = 240.0;   // the tempo view's range, bottom to top
}

void SongTrack::setView (View v)
{
    view = v;
    blocksView.setToggleState (v == View::blocks, juce::dontSendNotification);
    tempoView.setToggleState (v == View::tempo, juce::dontSendNotification);
    timeView.setToggleState (v == View::time, juce::dontSendNotification);
    dragTempo = -1;
    tempoDraft.reset();
    updateStatus();
    repaint();
}

juce::Point<float> SongTrack::pointOf (const song::TempoPoint& t) const
{
    const auto top = (float) lane.getY() + 18.0f, bottom = (float) lane.getBottom() - 8.0f;
    const auto y = bottom - (bottom - top) * (float) ((juce::jlimit (lowestBpm, highestBpm, t.bpm) - lowestBpm) / (highestBpm - lowestBpm));
    return { xOf (t.beat), y };
}

double SongTrack::bpmAtY (float y) const noexcept
{
    const auto top = (float) lane.getY() + 18.0f, bottom = (float) lane.getBottom() - 8.0f;
    return juce::jlimit (lowestBpm, highestBpm, lowestBpm + (highestBpm - lowestBpm) * (double) ((bottom - y) / juce::jmax (1.0f, bottom - top)));
}

int SongTrack::tempoAt (juce::Point<float> p) const
{
    const auto& s = processor.getSong();
    for (int i = 0; i < (int) s.tempos.size(); ++i)
        if (pointOf (s.tempos[(size_t) i]).getDistanceFrom (p) <= 8.0f)
            return i;
    return -1;
}

juce::PopupMenu SongTrack::tempoMenu (int index)
{
    juce::PopupMenu menu;
    const auto& s = processor.getSong();
    if (index < 0 || index >= (int) s.tempos.size())
        return menu;
    const auto& t = s.tempos[(size_t) index];
    menu.addSectionHeader (juce::String (juce::roundToInt (t.bpm)) + " BPM from bar " + juce::String (s.barAt (t.beat) + 1)
                           + ", beat " + juce::String (t.beat - s.barLines (t.beat)[(size_t) s.barAt (t.beat)] + 1.0, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));
    menu.addItem ("Ramp to the Next", index + 1 < (int) s.tempos.size(), t.ramp, [this, index]
    {
        edit ([index] (song::Song& song) { song.tempos[(size_t) index].ramp = ! song.tempos[(size_t) index].ramp; });
    });
    juce::PopupMenu set;
    for (const auto bpm : { 60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 160, 180 })
        set.addItem (juce::String (bpm) + " BPM", true, juce::roundToInt (t.bpm) == bpm, [this, index, bpm]
        {
            edit ([index, bpm] (song::Song& song) { song.moveTempo (index, song.tempos[(size_t) index].beat, bpm); });
        });
    menu.addSubMenu ("Tempo", set);
    menu.addItem ("Remove", [this, index] { edit ([index] (song::Song& song) { song.removeTempo (index); }); });
    return menu;
}

juce::PopupMenu SongTrack::meterMenu (double beat)
{
    juce::PopupMenu menu;
    const auto& s = processor.getSong();
    const auto at = s.snap (beat);
    const auto m = s.meterAt (at);
    menu.addSectionHeader ("From bar " + juce::String (s.barAt (at) + 1) + ": " + juce::String (m.numerator) + "/" + juce::String (m.denominator));
    juce::PopupMenu beats, length;
    for (int n = 1; n <= 15; ++n)
        beats.addItem (juce::String (n), true, n == m.numerator, [this, at, n, den = m.denominator]
        {
            edit ([at, n, den] (song::Song& song) { song.setMeter (at, n, den); });
        });
    for (const auto d : { 2, 4, 8, 16 })
        length.addItem (juce::String (d) + (d == 2 ? " (half notes)" : d == 4 ? " (quarter notes)" : d == 8 ? " (eighth notes)" : " (16th notes)"),
                        true, d == m.denominator, [this, at, d, num = m.numerator]
        {
            edit ([at, d, num] (song::Song& song) { song.setMeter (at, num, d); });
        });
    menu.addSubMenu ("Beats a Bar", beats);
    menu.addSubMenu ("Beat Length", length);
    const auto changeHere = std::any_of (s.meters.begin(), s.meters.end(), [at] (const song::Meter& x) { return std::abs (x.beat - at) < 1.0e-9; });
    menu.addItem ("Remove This Change", changeHere, false, [this, at] { edit ([at] (song::Song& song) { song.removeMeter (at); }); });
    return menu;
}

juce::PopupMenu SongTrack::trackMenu()
{
    juce::PopupMenu menu;
    const auto& s = processor.getSong();
    menu.addItem ("Import MIDI File...", [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Import a MIDI file as the song (or after it)", juce::File(), "*.mid;*.midi");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
        {
            const auto file = c.getResult();
            if (! file.existsAsFile())
                return;
            const auto options = juce::MessageBoxOptions()
                                     .withTitle ("Import " + file.getFileName())
                                     .withMessage ("Use the file's tempo and time signatures? (Without them the song keeps its own, "
                                                   "or your DAW's.)")
                                     .withButton ("With Them")
                                     .withButton ("Without")
                                     .withButton ("Cancel")
                                     .withAssociatedComponent (this);
            juce::AlertWindow::showAsync (options, [this, file] (int result)
            {
                if (result == 1 || result == 2)
                    importMidi (file, result == 1);
            });
        });
    });
    menu.addItem ("Bounce to Audio...", ! s.isEmpty() && bounceThread == nullptr, false, [this] { askBounce(); });
    menu.addSeparator();
    menu.addItem ("Remove All Tempo Changes (the DAW's tempo)", ! s.tempos.empty(), false, [this] { edit ([] (song::Song& song) { song.tempos.clear(); }); });
    menu.addItem ("Remove All Time Signature Changes", ! s.meters.empty(), false, [this] { edit ([] (song::Song& song) { song.meters.clear(); }); });
    return menu;
}

void SongTrack::importMidi (const juce::File& file, bool withTempo)
{
    if (processor.importSongMidi (file, withTempo) > 0)
        chosen = -1;
    updateStatus();
    repaint();
}

//==============================================================================
// BOUNCE (0.12.0)

void SongTrack::startBounce (const ParagonX1AudioProcessor::BounceOptions& options, const juce::File& folder)
{
    if (bounceThread != nullptr)
        return;
    bounceNote = "BOUNCING... 0%";
    bounceThread = std::make_unique<BounceThread> (processor, options, folder);
    bounceThread->startThread();
    updateStatus();
}

void SongTrack::askBounce()
{
    // What to bounce (one file, or one per output used), the bits, the gain; then where.
    auto window = std::make_shared<juce::AlertWindow> ("Bounce the song to audio",
                                                       "WAV files at the plugin's sample rate, from bar 1 through the song's tempo "
                                                       "changes, until the drums and effects have died away.",
                                                       juce::MessageBoxIconType::NoIcon, this);
    window->addComboBox ("what", { "One file: the whole kit", "A file per output, as routed (MAIN, OUT 2-16)" }, "Files");
    window->addComboBox ("bits", { "24-bit", "16-bit", "32-bit float" }, "Bits");
    window->addTextEditor ("gain", "0", "Gain (dB)");
    window->addButton ("Bounce...", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([this, window] (int result)
    {
        if (result != 1)
            return;
        ParagonX1AudioProcessor::BounceOptions o;
        o.perOutput = window->getComboBoxComponent ("what")->getSelectedItemIndex() == 1;
        o.bits = std::array<int, 3> { 24, 16, 32 }[(size_t) juce::jlimit (0, 2, window->getComboBoxComponent ("bits")->getSelectedItemIndex())];
        o.gainDb = juce::jlimit (-48.0f, 24.0f, window->getTextEditorContents ("gain").getFloatValue());
        chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the bounced files", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this, o] (const juce::FileChooser& c)
        {
            if (const auto folder = c.getResult(); folder != juce::File())
                startBounce (o, folder);
        });
    }));
}

void SongTrack::showNote (const juce::String& text, double seconds)
{
    note = text;
    noteUntil = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
    updateStatus();
}
