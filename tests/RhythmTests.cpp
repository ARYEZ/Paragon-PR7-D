// FIND SIMILAR: a groove's rhythm by drum group (the index's), and how close a beat is to a groove (0.98.0's matchBeat:
// the kick and snare pattern 90% of it, the owner's weighing).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "grooves/Rhythm.h"

using Catch::Matchers::WithinAbs;

namespace
{
    using grooves::Lane;
    using grooves::Rhythm;

    Rhythm rhythm (std::initializer_list<std::pair<Lane, std::vector<double>>> lanes, double length = 8.0, double perBar = 4.0)
    {
        Rhythm r;
        r.lengthBeats = length;
        r.beatsPerBar = perBar;
        for (const auto& [lane, beats] : lanes)
            r.beats[(size_t) lane] = beats;
        return r;
    }

    std::vector<double> every (double step, double length, double offset = 0.0)
    {
        std::vector<double> b;
        for (auto t = offset; t < length - 1e-9; t += step)
            b.push_back (t);
        return b;
    }

    // A 2-bar rock beat: kick on 1 and 3 (and the "and" of 3 in bar 2), snare on 2 and 4, eighth hats.
    Rhythm rock (Lane hand = Lane::hats)
    {
        return rhythm ({ { Lane::kick, { 0.0, 2.0, 4.0, 6.0, 6.5 } }, { Lane::snare, { 1.0, 3.0, 5.0, 7.0 } }, { hand, every (0.5, 8.0) } });
    }
}

TEST_CASE ("RHYTHM: a groove's rhythm through its map, kept as text to the twelfth of a beat", "[similar]")
{
    grooves::Groove g;
    g.lengthBeats = 8.0;
    g.hits = { { 0.0, 36, 1.0f }, { 1.0, 38, 1.0f }, { 1.0 / 3.0, 22, 1.0f }, { 2.0, 51, 1.0f }, { 3.0, 49, 1.0f },
               { 3.5, 44, 1.0f }, { 40.0, 36, 1.0f } };
    const auto r = grooves::rhythmOf (g, synth::drums::notemap::grooveLibrary());
    CHECK (r.beats[(size_t) Lane::kick] == std::vector<double> { 0.0 });   // the one past 32 beats left out
    CHECK (r.beats[(size_t) Lane::snare] == std::vector<double> { 1.0 });
    CHECK (r.beats[(size_t) Lane::hats].size() == 1);                        // 22: the hats (closed edge); 44 (pedal) not a lane
    CHECK (r.beats[(size_t) Lane::ride] == std::vector<double> { 2.0 });
    CHECK (r.beats[(size_t) Lane::crash] == std::vector<double> { 3.0 });
    const auto back = Rhythm::decode (r.encode());
    CHECK_THAT (back.beats[(size_t) Lane::hats][0], WithinAbs (1.0 / 3.0, 1e-9));
    CHECK_THAT (back.lengthBeats, WithinAbs (8.0, 1e-9));
    CHECK (back.numHits() == r.numHits());
    CHECK (grooves::firstBars (r, 2.0).numHits() == 3);   // kick, triplet hat, snare
}

//==============================================================================
// 0.31.0: the fixes the audit on two real groove packs called for.
namespace
{
    Rhythm withVelocities (Rhythm r, Lane lane, std::vector<float> v)
    {
        r.velocities[(size_t) lane] = std::move (v);
        return r;
    }
}


//==============================================================================
// 0.98.0: FIND SIMILAR with a beat.
namespace
{
    using grooves::matchBeat;

    // A 2-bar djent-ish beat: a syncopated sixteenth kick, snare on 3 of each bar (half time), eighth hats.
    Rhythm djent (std::vector<double> kick = { 0.0, 0.75, 1.5, 2.5, 3.25, 4.0, 4.75, 5.5, 6.5, 7.0, 7.25 },
                  std::vector<double> snare = { 2.0, 6.0 }, Lane hand = Lane::hats, std::vector<double> handBeats = every (0.5, 8.0))
    {
        return rhythm ({ { Lane::kick, kick }, { Lane::snare, snare }, { hand, handBeats } });
    }
}

TEST_CASE ("FIND SIMILAR 0.98.0: the same beat is 1; nothing in it, or nothing in the groove, 0", "[similar]")
{
    CHECK_THAT (matchBeat (djent(), djent()), WithinAbs (1.0, 1e-9));
    CHECK_THAT (matchBeat (rock(), rock()), WithinAbs (1.0, 1e-9));
    CHECK (matchBeat (Rhythm(), rock()) == 0.0);
    CHECK (matchBeat (rock(), Rhythm()) == 0.0);
}

TEST_CASE ("FIND SIMILAR 0.98.0: the kick and snare pattern is 90% of the match", "[similar]")
{
    const auto beat = djent();
    // The same kick and snare, the riding hand on a ride in quarters with a crash and a tom fill: still near the top.
    const auto sameFeet = rhythm ({ { Lane::kick, beat.beats[(size_t) Lane::kick] }, { Lane::snare, beat.beats[(size_t) Lane::snare] },
                                    { Lane::ride, every (1.0, 8.0) }, { Lane::crash, { 0.0 } }, { Lane::toms, { 7.0, 7.25, 7.5, 7.75 } } });
    // The very same hats, but a four-on-the-floor kick under the same snare.
    const auto sameHats = djent ({ 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0 });
    // The same hats, the kick and snare of a rock beat.
    const auto rockFeet = djent ({ 0.0, 2.0, 4.0, 6.0 }, { 1.0, 3.0, 5.0, 7.0 });
    const auto a = matchBeat (beat, sameFeet), b = matchBeat (beat, sameHats), c = matchBeat (beat, rockFeet);
    CHECK (a >= 0.9);
    CHECK (a > b + 0.25);
    CHECK (b > c);
    CHECK (b < 0.75);
    CHECK (c < 0.45);   // (half time, its snare on 3 and kick on 1 line up with the beat's: x 0.85)
    // Hats alone can't lift a groove over one with the right kick and snare: at most 10%.
    CHECK_THAT (matchBeat (beat, rhythm ({ { Lane::hats, every (0.5, 8.0) } })), WithinAbs (grooves::handWeight + grooves::otherWeight, 1e-9));
}

TEST_CASE ("FIND SIMILAR 0.98.0: notes must be where the beat has them (a sixteenth away is another pattern)", "[similar]")
{
    const auto beat = djent();
    // Played a little loose (10 ms at 120 BPM: a fiftieth of a beat): still the same beat.
    auto loose = beat;
    for (auto& k : loose.beats[(size_t) Lane::kick])
        k += 0.02;
    CHECK (matchBeat (beat, loose) > 0.95);
    // Two of its eleven kicks a sixteenth later: clearly less (the old tapping rules called it the same).
    auto moved = beat;
    moved.beats[(size_t) Lane::kick][1] = 1.0;
    moved.beats[(size_t) Lane::kick][6] = 5.0;
    const auto m = matchBeat (beat, moved);
    CHECK (m < 0.9);
    CHECK (m > 0.7);
}

TEST_CASE ("FIND SIMILAR 0.98.0: a groove's extra kicks and snares count against it; ghost notes less", "[similar]")
{
    const auto beat = rock();
    auto busier = beat;
    busier.beats[(size_t) Lane::kick] = { 0.0, 0.75, 2.0, 2.75, 4.0, 4.75, 6.0, 6.5, 6.75 };
    CHECK (matchBeat (beat, busier) < 0.85);
    // The same extra snares, ghosted (under 55% of the loudest) or as loud: the ghosts cost less.
    const std::vector<double> snares { 1.0, 1.75, 3.0, 3.75, 5.0, 5.75, 7.0, 7.75 };
    auto ghosts = withVelocities (rhythm ({ { Lane::kick, beat.beats[(size_t) Lane::kick] }, { Lane::snare, snares },
                                            { Lane::hats, every (0.5, 8.0) } }),
                                  Lane::snare, { 1.0f, 0.3f, 1.0f, 0.3f, 1.0f, 0.3f, 1.0f, 0.3f });
    auto loud = rhythm ({ { Lane::kick, beat.beats[(size_t) Lane::kick] }, { Lane::snare, snares }, { Lane::hats, every (0.5, 8.0) } });
    CHECK (matchBeat (beat, ghosts) > matchBeat (beat, loud) + 0.05);
}

TEST_CASE ("FIND SIMILAR 0.98.0: a groove's every bar tried; hi-hat and ride the same hand", "[similar]")
{
    // The beat is the second bar of a two-bar groove whose first bar is something else.
    const auto beat = rhythm ({ { Lane::kick, { 0.0, 0.5, 2.0 } }, { Lane::snare, { 1.0, 3.0 } } }, 4.0);
    const auto groove = rhythm ({ { Lane::kick, { 0.0, 1.0, 2.0, 3.0, 4.0, 4.5, 6.0 } }, { Lane::snare, { 0.5, 2.5, 5.0, 7.0 } } });
    CHECK_THAT (matchBeat (beat, groove), WithinAbs (1.0, 1e-9));
    // A one-bar groove loops under a two-bar beat.
    const auto oneBar = rhythm ({ { Lane::kick, { 0.0, 2.0 } }, { Lane::snare, { 1.0, 3.0 } } }, 4.0);
    CHECK_THAT (matchBeat (rhythm ({ { Lane::kick, { 0.0, 2.0, 4.0, 6.0 } }, { Lane::snare, { 1.0, 3.0, 5.0, 7.0 } } }), oneBar),
                WithinAbs (1.0, 1e-9));
    CHECK_THAT (matchBeat (rock (Lane::hats), rock (Lane::ride)), WithinAbs (1.0, 1e-9));
}

TEST_CASE ("FIND SIMILAR 0.98.0: half and double time; another bar length, feel or tempo counts less", "[similar]")
{
    // A half-time beat at 180 (snare on 3) and the same groove written at 90 (snare on 2 and 4, in half as many beats).
    const auto beat = rhythm ({ { Lane::kick, { 0.0, 4.0 } }, { Lane::snare, { 2.0, 6.0 } } });
    const auto written = rhythm ({ { Lane::kick, { 0.0, 2.0 } }, { Lane::snare, { 1.0, 3.0 } } }, 4.0);
    grooves::BeatInfo fast { 180.0, true }, slow { 90.0, true };
    CHECK_THAT (matchBeat (beat, written, fast, slow), WithinAbs (0.85, 1e-9));
    CHECK (matchBeat (beat, written, fast, slow) > matchBeat (beat, rhythm ({ { Lane::kick, { 0.0, 1.0, 2.0, 3.0 } },
                                                                             { Lane::snare, { 1.0, 3.0 } } }, 4.0), fast, slow));
    // The same notes in 3/4: 3/4 as much.
    const auto four = rhythm ({ { Lane::kick, { 0.0, 3.0 } }, { Lane::snare, { 1.5 } } }, 6.0, 4.0);
    const auto three = rhythm ({ { Lane::kick, { 0.0, 3.0 } }, { Lane::snare, { 1.5 } } }, 6.0, 3.0);
    CHECK_THAT (matchBeat (four, three), WithinAbs (0.75, 1e-9));
    // Another feel: x 0.9. Tempos an octave apart: x 0.9; closer, less taken off.
    grooves::BeatInfo straight { 120.0, true, grooves::Feel::straight, true }, swung { 120.0, true, grooves::Feel::swung, true };
    CHECK_THAT (matchBeat (rock(), rock(), straight, swung), WithinAbs (0.9, 1e-9));
    CHECK_THAT (matchBeat (rock(), rock(), { 200.0, true }, { 100.0, true }), WithinAbs (0.9, 1e-9));
    const auto near = matchBeat (rock(), rock(), { 130.0, true }, { 120.0, true });
    CHECK (near < 1.0);
    CHECK (near > 0.98);
}

TEST_CASE ("RHYTHM 0.31.0: the clap is a snare; velocities kept; up to four bars searched with", "[similar]")
{
    using namespace synth::drums::notemap;
    CHECK (grooves::laneOf (CLP) == (int) Lane::snare);
    CHECK (grooves::laneOf (PH) == -1);   // the pedal hat is a foot, not the riding hand

    // The index keeps velocities (softer than full only), and reads an index from before 0.31.0 as all full.
    auto r = withVelocities (rhythm ({ { Lane::snare, { 1.0, 1.75, 3.0 } } }), Lane::snare, { 1.0f, 0.25f, 0.8f });
    const auto text = r.encode();
    CHECK (text.contains ("21~32"));
    const auto back = Rhythm::decode (text);
    REQUIRE (back.beats[(size_t) Lane::snare].size() == 3);
    CHECK_THAT (back.velocityOf ((int) Lane::snare, 1), WithinAbs (32.0 / 127.0, 1e-6));
    CHECK_THAT (back.velocityOf ((int) Lane::snare, 0), WithinAbs (1.0, 1e-6));
    const auto old = Rhythm::decode ("8.0000;4.0000;1:12,21,36");
    CHECK_THAT (old.velocityOf ((int) Lane::snare, 1), WithinAbs (1.0, 1e-6));

    // A dropped file or a groove searches with up to four bars.
    const auto eight = rhythm ({ { Lane::kick, every (1.0, 32.0) } }, 32.0);
    const auto search = grooves::searchRhythm (eight);
    CHECK_THAT (search.lengthBeats, WithinAbs (16.0, 1e-9));
    CHECK (search.beats[(size_t) Lane::kick].size() == 16);
    CHECK_THAT (grooves::searchRhythm (rock()).lengthBeats, WithinAbs (8.0, 1e-9));   // shorter: all of it
}
