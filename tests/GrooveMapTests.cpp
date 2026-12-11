// 0.96.0: EACH GROOVE'S OWN MAP. The owner: some grooves played the wrong drums (a ride for a tom), changing a map
// between ROOT and GROOVE LIBRARY fixed some and broke others, "no consistent reason". Found: one map per linked
// folder although the packs in it were written for different layouts; a pack's NOTE MAP menu set the whole linked
// folder's; nested linked folders took whichever came first; files dropped from outside went through the kit's own
// map. Now each groove is read with its own (AUTOMATIC by default, worked out from its names and notes; a choice on
// any folder for that folder), and the same map wherever it's played. Also: a track's end counts only for tracks with
// notes, a tempo in a name only from the file and the three folders above it.
#include <catch2/catch_test_macros.hpp>

#include "PluginTestUtils.h"
#include "ui/SongTrack.h"

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;
    using namespace synth::drums::notemap;

    struct Plugin
    {
        juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ParagonGrooveMapTests");
        ParagonX1AudioProcessor p;
        Plugin()
        {
            folder.deleteRecursively();
            p.useRigFolder (folder.getChildFile ("Rigs"));
            p.setPlayConfigDetails (0, 2, sampleRate, blockSize);
            p.prepareToPlay (sampleRate, blockSize);
        }
        ~Plugin() { folder.deleteRecursively(); }
    };

    // A MIDI file of `notes` (beat, note) at `bpm` (0: no tempo), 4/4; `endBeats` the drum track's end (0: its notes');
    // `conductorEnd` (> 0): a first track with only the tempo, ending there.
    juce::File writeMidi (const juce::File& file, std::vector<std::pair<double, int>> notes, double bpm = 100.0, double endBeats = 0.0,
                          double conductorEnd = 0.0, const juce::String& text = {})
    {
        constexpr int ticks = 480;
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (ticks);
        juce::MidiMessageSequence drums;
        if (conductorEnd > 0.0)
        {
            juce::MidiMessageSequence conductor;
            if (bpm > 0.0)
                conductor.addEvent (juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60.0e6 / bpm)), 0.0);
            auto end = juce::MidiMessage::endOfTrack();
            end.setTimeStamp (conductorEnd * ticks);
            conductor.addEvent (end);
            midi.addTrack (conductor);
        }
        else if (bpm > 0.0)
            drums.addEvent (juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60.0e6 / bpm)), 0.0);
        if (text.isNotEmpty())
            drums.addEvent (juce::MidiMessage::textMetaEvent (1, text), 0.0);
        drums.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0.0);
        for (const auto& [beat, note] : notes)
        {
            drums.addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) 100), beat * ticks);
            drums.addEvent (juce::MidiMessage::noteOff (10, note), beat * ticks + ticks / 8);
        }
        auto end = juce::MidiMessage::endOfTrack();
        end.setTimeStamp (endBeats > 0.0 ? endBeats * ticks : drums.getEndTime());
        drums.addEvent (end);
        drums.updateMatchedPairs();
        midi.addTrack (drums);
        file.getParentDirectory().createDirectory();
        juce::FileOutputStream out (file);
        out.setPosition (0);
        out.truncate();
        midi.writeTo (out);
        return file;
    }

    // A General MIDI tom fill: 50 (high tom), 48, 47, 45, 43, 41, with a kick and crash.
    const std::vector<std::pair<double, int>> gmFill { { 0.0, 36 }, { 0.0, 49 }, { 2.0, 50 }, { 2.25, 50 }, { 2.5, 48 }, { 2.75, 47 },
                                                       { 3.0, 45 }, { 3.25, 43 }, { 3.5, 41 }, { 3.75, 41 } };
    // A groove library beat: hats on 22 (closed edge) and 61 (closed tip), kick, snare, a tom on 48.
    const std::vector<std::pair<double, int>> libraryBeat { { 0.0, 36 }, { 0.0, 22 }, { 0.5, 61 }, { 1.0, 38 }, { 1.0, 22 }, { 1.5, 61 },
                                                            { 2.0, 36 }, { 2.0, 22 }, { 3.0, 38 }, { 3.5, 48 } };

    std::vector<int> slotsOf (const grooves::Groove& g)
    {
        std::vector<int> s;
        for (const auto& h : g.hits)
            s.push_back (slotOf (g.map, h.note));
        return s;
    }
}

TEST_CASE ("GROOVE MAPS 0.96.0: AUTOMATIC reads a General MIDI fill and a groove library beat each as written", "[groove-map][grooves]")
{
    Plugin t;
    const auto gm = writeMidi (t.folder.getChildFile ("In/Pack A/Fill 01.mid"), gmFill);
    const auto library = writeMidi (t.folder.getChildFile ("In/Pack B/Beat 01.mid"), libraryBeat);
    const auto core = writeMidi (t.folder.getChildFile ("In/Pack C/Rock 01.mid"), { { 0.0, 36 }, { 0.0, 42 }, { 1.0, 38 }, { 1.0, 42 }, { 2.0, 51 } });

    // From outside the linked folders: AUTOMATIC.
    const auto a = t.p.readGroove (gm);
    REQUIRE (a.has_value());
    CHECK (a->layoutKnown);
    CHECK (a->layout == Layout::generalMidi);
    CHECK (slotsOf (*a) == std::vector<int> { BD, CY, HT, HT, HT, MT, MT, LT, T4, T4 });   // toms, never a cymbal's mute hit
    const auto b = t.p.readGroove (library);
    REQUIRE (b.has_value());
    CHECK (b->layout == Layout::grooveLibrary);
    CHECK (slotsOf (*b) == std::vector<int> { BD, HSH, CH, SD, HSH, CH, BD, HSH, SD, HT });
    const auto c = t.p.readGroove (core);   // notes both layouts read alike: GROOVE LIBRARY
    REQUIRE (c.has_value());
    CHECK (c->layout == Layout::grooveLibrary);
    CHECK (slotsOf (*c) == std::vector<int> { BD, CH, SD, CH, RD });

    // A name that says: a "GM" folder, an "EZD" one (whatever the notes).
    const auto named = writeMidi (t.folder.getChildFile ("In/Metal Pack/GM/Verse 01.mid"), { { 0.0, 36 }, { 1.0, 38 } });
    CHECK (t.p.readGroove (named)->layout == Layout::generalMidi);
    CHECK (t.p.readGroove (named)->mapWhy.contains ("GM"));
    const auto ezd = writeMidi (t.folder.getChildFile ("In/Metal Pack/EZD Map/Fill 02.mid"), gmFill);
    CHECK (t.p.readGroove (ezd)->layout == Layout::grooveLibrary);
    // One mute hit alone doesn't make a groove library beat General MIDI.
    auto oneMute = libraryBeat;
    oneMute.push_back ({ 3.75, 50 });
    const auto muted = writeMidi (t.folder.getChildFile ("In/Pack D/Beat 02.mid"), oneMute);
    CHECK (t.p.readGroove (muted)->layout == Layout::grooveLibrary);
}

TEST_CASE ("GROOVE MAPS 0.96.0: a pack's NOTE MAP is that pack's; the deepest choice wins; old settings come back AUTOMATIC", "[groove-map][grooves]")
{
    Plugin t;
    auto& library = t.p.getGrooveLibrary();
    const auto root = t.folder.getChildFile ("Grooves");
    const auto packA = root.getChildFile ("Pack A"), packB = root.getChildFile ("Pack B");
    const auto a = writeMidi (packA.getChildFile ("Fill.mid"), gmFill);
    const auto b = writeMidi (packB.getChildFile ("Beat.mid"), libraryBeat);
    REQUIRE (library.addFolder (root));
    library.scanNow();
    CHECK (library.getFolders()[0].automatic);
    CHECK (t.p.readGroove (a)->layout == Layout::generalMidi);
    CHECK (t.p.readGroove (b)->layout == Layout::grooveLibrary);
    // The index keeps each groove's layout.
    {
        const auto cat = library.getCatalogue();
        for (const auto& e : cat->entries)
            CHECK (e.layout == (int) (e.file == a ? Layout::generalMidi : Layout::grooveLibrary));
    }

    // ROOT set on Pack B only (its menu): Pack A untouched; the linked folder still AUTOMATIC.
    library.setFolderMap (packB, (int) Layout::root);
    library.scanNow();
    CHECK (library.getFolders()[0].automatic);
    CHECK (library.folderMapOn (packB) == std::optional<int> ((int) Layout::root));
    CHECK (! library.folderMapOn (packA).has_value());
    CHECK (t.p.readGroove (b)->layout == Layout::root);
    CHECK (t.p.readGroove (b)->mapWhy.contains ("Pack B"));
    CHECK (t.p.readGroove (a)->layout == Layout::generalMidi);
    // A folder inside Pack B with its own choice: the deepest wins.
    const auto inner = writeMidi (packB.getChildFile ("Fills/Fill 2.mid"), libraryBeat);
    CHECK (t.p.readGroove (inner)->layout == Layout::root);
    library.setFolderMap (packB.getChildFile ("Fills"), (int) Layout::grooveLibrary);
    CHECK (t.p.readGroove (inner)->layout == Layout::grooveLibrary);
    // Back to the folder above's.
    library.clearFolderMap (packB);
    CHECK (t.p.readGroove (b)->layout == Layout::grooveLibrary);

    // Kept in Grooves.xml.
    {
        grooves::Library again (t.folder.getChildFile ("Rigs/Grooves.xml"), t.folder.getChildFile ("Rigs/Groove Index.xml"));
        CHECK (again.folderMapOn (packB.getChildFile ("Fills")) == std::optional<int> ((int) Layout::grooveLibrary));
        CHECK (again.getFolders()[0].automatic);
    }
    // A Grooves.xml from before 0.96.0 (a linked folder on ROOT): AUTOMATIC now.
    {
        const auto old = t.folder.getChildFile ("Old/Grooves.xml");
        old.getParentDirectory().createDirectory();
        old.replaceWithText ("<Grooves subfolders=\"1\"><Folder path=\"" + root.getFullPathName() + "\" map=\"0\"/></Grooves>");
        grooves::Library before (old, t.folder.getChildFile ("Old/Groove Index.xml"));
        REQUIRE (before.getFolders().size() == 1);
        CHECK (before.getFolders()[0].automatic);
    }
}

TEST_CASE ("GROOVE MAPS 0.96.0: nested linked folders: a groove is the deepest folder's", "[groove-map][grooves]")
{
    Plugin t;
    auto& library = t.p.getGrooveLibrary();
    const auto inner = t.folder.getChildFile ("All/Toontrack");
    const auto file = writeMidi (inner.getChildFile ("Beat.mid"), libraryBeat);
    REQUIRE (library.addFolder (inner));
    REQUIRE (library.addFolder (t.folder.getChildFile ("All")));   // (a parent linked after its child)
    library.setLayout (0, Layout::grooveLibrary);
    library.setLayout (1, Layout::generalMidi);
    library.scanNow();
    const auto innerIndex = library.getFolders()[0].folder == inner ? 0 : 1;
    CHECK (library.folderOfFile (file) == innerIndex);
    CHECK (t.p.readGroove (file)->layout == Layout::grooveLibrary);
    const auto cat = library.getCatalogue();
    REQUIRE (cat->entries.size() == 1);
    CHECK (cat->entries[0].folder == innerIndex);
}

TEST_CASE ("GROOVE MAPS 0.96.0: one groove, the same drums everywhere: the list, the song track, the sequencer, a file dropped", "[groove-map][grooves]")
{
    Plugin t;
    const auto file = writeMidi (t.folder.getChildFile ("Outside/Fill.mid"), gmFill);
    // The kit's own map on ROOT: it no longer decides how a groove file reads.
    testkit::set (t.p, ParamIDs::drumsMap, (float) (int) Layout::root);
    const auto g = t.p.readGroove (file);
    REQUIRE (g.has_value());
    const auto expected = slotsOf (*g);

    // Dropped on the song track.
    SongTrack strip (t.p);
    strip.setBounds (0, 0, 1200, 148);
    strip.filesDropped ({ file.getFullPathName() }, 400, 80);
    REQUIRE (t.p.getSong().blocks.size() == 1);
    std::vector<int> songSlots;
    for (const auto& h : t.p.getSong().blocks[0].hits)
        songSlots.push_back (h.slot);
    std::vector<int> want;
    for (const auto s : expected)
        if (s >= 0)
            want.push_back (s);
    CHECK (songSlots == want);

    // Dropped on the sequencer's grid.
    const auto r = t.p.grooveFileToPattern (file, 0);
    CHECK (r.placed == (int) want.size());
    std::vector<int> rows;
    for (const auto& n : t.p.getModMatrix().drumPatterns[0].notes)
        rows.push_back (n.row);
    CHECK (rows == want);

    // Heard: the toms, not the ride and crash ROOT would have made of 48 and 47.
    CHECK (std::count (want.begin(), want.end(), (int) HT) == 3);
    CHECK (std::count (want.begin(), want.end(), (int) RD) == 0);
}

TEST_CASE ("GROOVE MAPS 0.96.0: a groove dragged out on this kit's notes reads back as the same drums (its mark)", "[groove-map][grooves]")
{
    Plugin t;
    const auto file = writeMidi (t.folder.getChildFile ("Outside/Beat.mid"), libraryBeat);
    testkit::set (t.p, ParamIDs::drumsMap, (float) (int) Layout::root);   // the kit on ROOT: the file is rewritten onto its keys
    const auto g = t.p.readGroove (file);
    REQUIRE (g.has_value());
    const auto dragged = t.p.grooveDragFile (*g, 0);
    REQUIRE (dragged.existsAsFile());
    const auto back = t.p.readGroove (dragged);
    REQUIRE (back.has_value());
    CHECK (back->layout == Layout::root);
    CHECK (back->mapWhy.contains ("PR7-D"));
    std::vector<int> before, after;
    for (const auto s : slotsOf (*g))
        before.push_back (s == HSH ? (int) HSH : s);
    for (const auto s : slotsOf (*back))
        after.push_back (s);
    CHECK (after == before);
}

TEST_CASE ("GROOVE TEMPO and LENGTH 0.96.0: a tempo track's end doesn't stretch a groove; a tempo in a name only from nearby", "[groove-map][grooves]")
{
    Plugin t;
    // Two bars of drums; the tempo track ends at beat 128 (a whole song): two bars, not 32.
    const auto file = writeMidi (t.folder.getChildFile ("Tempo/Beat.mid"), { { 0.0, 36 }, { 4.0, 36 }, { 7.0, 38 } }, 140.0, 0.0, 128.0);
    const auto g = t.p.readGroove (file);
    REQUIRE (g.has_value());
    CHECK (g->bars == 2);
    CHECK (g->lengthBeats == 8.0);
    CHECK (g->bpm == 140.0);
    CHECK (g->tempoFrom == grooves::TempoFrom::file);

    // No tempo in the file: a "95 BPM" folder right above it is taken, one five levels up isn't.
    const auto near = writeMidi (t.folder.getChildFile ("Lib/Pack 95 BPM/Verse.mid"), { { 0.0, 36 } }, 0.0);
    CHECK (t.p.readGroove (near)->bpm == 95.0);
    CHECK (t.p.readGroove (near)->tempoFrom == grooves::TempoFrom::name);
    CHECK (t.p.readGroove (near)->tempoName == "Pack 95 BPM");
    const auto far = writeMidi (t.folder.getChildFile ("Lib/All 170 BPM/a/b/c/d/Verse.mid"), { { 0.0, 36 } }, 0.0);
    CHECK (! t.p.readGroove (far)->bpmKnown);
}

TEST_CASE ("GROOVE MAPS 0.96.0: the PLAYING line says its tempo and map, and why", "[groove-map][grooves]")
{
    Plugin t;
    const auto file = writeMidi (t.folder.getChildFile ("Pack/GM/Fill.mid"), gmFill, 132.0);
    const auto g = t.p.readGroove (file);
    REQUIRE (g.has_value());
    t.p.playGroove (*g, 0, true);
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer none;
    t.p.processBlock (buffer, none);
    const auto info = t.p.getGrooveInfo();
    CHECK (info.playing);
    CHECK (info.layoutName == "General MIDI");
    CHECK (info.mapWhy.contains ("GM"));
    CHECK (info.ownBpm == 132.0);
}

namespace
{
    struct PlayingHost final : juce::AudioPlayHead
    {
        double bpm = 120.0, ppq = 0.0;
        bool playing = true;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setBpm (bpm);
            info.setPpqPosition (ppq);
            info.setIsPlaying (playing);
            return info;
        }
    };
}

TEST_CASE ("GROOVE PREVIEW 0.96.0: looping at the song's tempo while the DAW plays, it keeps to the song's beats", "[groove-map][grooves][groove-player]")
{
    Plugin t;
    testkit::useRootKeys (t.p);
    const auto burst = testkit::tone ([] (double) { return 1.0; }, 100.0, 0.02, 0.5f, 1, sampleRate);
    testkit::useSample (t.p, BD, burst);
    PlayingHost host;
    host.ppq = 0.75;   // clicked three quarters into the song's first beat
    t.p.setPlayHead (&host);
    grooves::Groove g;
    g.file = juce::File ("/x/Beat.mid");
    g.lengthBeats = 4.0;
    g.hits = { { 0.0, 36, 1.0f }, { 1.0, 36, 1.0f }, { 2.0, 36, 1.0f }, { 3.0, 36, 1.0f } };
    t.p.playGroove (g, 0, true);
    std::vector<float> out;
    juce::AudioBuffer<float> buffer (2, blockSize);
    juce::MidiBuffer none;
    for (int done = 0; done < (int) (2.0 * sampleRate); done += blockSize)
    {
        buffer.clear();
        t.p.processBlock (buffer, none);
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);
        host.ppq += blockSize / sampleRate * host.bpm / 60.0;
    }
    t.p.setPlayHead (nullptr);
    // The kicks on the song's beats: beat 1 a quarter beat in (6000 samples at 120), then every 24000.
    std::vector<int> starts;
    int quiet = 1 << 20;
    for (int i = 0; i < (int) out.size(); ++i)
    {
        if (std::abs (out[(size_t) i]) > 1.0e-6f)
        {
            if (quiet >= 240)
                starts.push_back (i);
            quiet = 0;
        }
        else
            ++quiet;
    }
    CHECK (starts == std::vector<int> { 6000, 30000, 54000, 78000 });
}
