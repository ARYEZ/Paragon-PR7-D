// FIND SIMILAR: a groove's rhythm, drum group by drum group (kept in the index), and how close one beat is to another.
// Our own design (PR7-D 0.6.0's TAP TO FIND, plan stage d part 3; tapping removed in 0.98.0, the owner's choice: a MIDI
// beat is dropped, or a groove picked, and every groove gets a match from 0 to 1).
#pragma once

#include "Groove.h"

#include <memory>

namespace grooves
{
    // The drum groups compared. Others (pedal hat, clap, percussion) aren't compared.
    enum class Lane { kick, snare, hats, ride, toms, crash };
    inline constexpr int numLanes = 6;
    inline const juce::StringArray laneNames { "KICK", "SNARE", "HI-HAT", "RIDE", "TOMS", "CRASH" };
    int laneOf (int slot) noexcept;       // the kit's slot's group, or -1

    // Where each group's hits are, in beats from the start; the rhythm loops every lengthBeats.
    struct Rhythm
    {
        double lengthBeats = 8.0, beatsPerBar = 4.0;
        std::array<std::vector<double>, numLanes> beats;   // each in time order
        // 0.31.0: each hit's velocity (0 to 1), beside `beats`; empty: all full (an index from before 0.31.0).
        std::array<std::vector<float>, numLanes> velocities;

        float velocityOf (int lane, size_t hit) const noexcept
        {
            const auto& v = velocities[(size_t) lane];
            return hit < v.size() ? v[hit] : 1.0f;
        }
        void add (int lane, double beat, float velocity = 1.0f);   // in time order (velocities kept alongside)

        bool isEmpty() const noexcept
        {
            return std::all_of (beats.begin(), beats.end(), [] (const auto& b) { return b.empty(); });
        }
        int numHits() const noexcept
        {
            auto n = 0;
            for (const auto& b : beats)
                n += (int) b.size();
            return n;
        }

        // As text for the index: "length;perBar;lane:twelfths,twelfths...|lane:...": beats to a twelfth of a beat
        // (sixteenths and triplets alike land on it), at most the first `maxBeats` (32: eight bars of 4/4). 0.31.0: a
        // hit softer than full has "~velocity" (1-126) after it.
        static constexpr double maxBeats = 32.0;
        juce::String encode() const;
        static Rhythm decode (const juce::String&);
    };

    // A groove's rhythm through `layout` (which drum each note is), its first maxBeats.
    Rhythm rhythmOf (const Groove&, const synth::drums::notemap::Map& layout);
    // The first `lengthBeats` of a groove: a MIDI file dropped, a groove to find more like.
    Rhythm firstBars (const Rhythm&, double lengthBeats);
    // What a dropped file or a groove searches with (0.31.0): its first four bars (all of it when shorter).
    inline constexpr int searchBars = 4;
    Rhythm searchRhythm (const Rhythm&);
    // FIND SIMILAR with a beat (0.98.0: a MIDI file dropped, song blocks dragged in, a groove's "find similar"): exact
    // notes, not a sketch, so their own rules (until 0.98.0 they went through TAP TO FIND's rules, made for rough taps: grooves that had little to do with it came first).
    // Our design, weighed as the owner asked: the kick and snare pattern is 90% of the match.
    // - Notes are the same only within `beatTolerance` (a 24th of a beat: a sixteenth away is another pattern), the
    //   nearest pairs first, one to one; fully within half of it (a player's looseness), then less, to half at the edge.
    // - Each part scores 2 x matched / (the beat's notes + the groove's): notes either side has and the other doesn't
    //   count against it alike. Ghost notes (under 55% of their drum's loudest) weigh 0.35 of a note.
    // - KICK and SNARE together 90%, the riding hand (hi-hat and ride as one) 7%, toms and crashes 3%; a part neither
    //   has agrees fully.
    // - The groove (looped) is tried from each of its bars, and also at half and double time (x 0.85: the same time
    //   first); another bar length x 0.75; another feel (straight / swung, both known) x 0.9; tempi apart by an octave
    //   or more x 0.9 (less apart, less).
    struct BeatInfo
    {
        double bpm = 0.0;
        bool bpmKnown = false;
        Feel feel = Feel::straight;
        bool feelKnown = false;
    };
    inline constexpr double beatTolerance = 1.0 / 24.0;
    inline constexpr double kickSnareWeight = 0.9, handWeight = 0.07, otherWeight = 0.03;
    double matchBeat (const Rhythm& query, const Rhythm& groove, const BeatInfo& queryInfo = {},
                      const BeatInfo& grooveInfo = {});

    // QUANTIZE's grids.
    inline const juce::StringArray quantizeNames { "1/4", "1/8", "1/16", "1/8 Triplet", "1/16 Triplet" };
    inline double gridOf (int quantize) noexcept
    {
        constexpr double grids[] = { 1.0, 0.5, 0.25, 1.0 / 3.0, 1.0 / 6.0 };
        return grids[juce::jlimit (0, 4, quantize)];
    }
}
