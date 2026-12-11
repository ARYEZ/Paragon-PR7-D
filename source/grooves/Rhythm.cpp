#include "Rhythm.h"

#include <set>

namespace grooves
{
    using namespace synth::drums::notemap;

    int laneOf (int slot) noexcept
    {
        switch (slot)
        {
            case BD: return (int) Lane::kick;
            case SD: case SD2: case RIM: case CLP: return (int) Lane::snare;   // 0.31.0: the clap too (an electronic backbeat)
            case CH: case OH: case HH: case HO1: case HO3: case HSH: return (int) Lane::hats;
            case RD: case RB: case RE: return (int) Lane::ride;
            case LT: case MT: case HT: case T4: case T5: return (int) Lane::toms;
            case CY: case CR2: case CHN: case SPL: case C1C: case C2C: case CHC: case SPC:
            case C3: case C4: case C5: case C6: case CFX: case CH2: return (int) Lane::crash;
            default: return -1;   // the pedal hat (a foot), percussion
        }
    }

    juce::String Rhythm::encode() const
    {
        juce::StringArray lanes;
        for (int l = 0; l < numLanes; ++l)
        {
            juce::StringArray at;
            for (size_t i = 0; i < beats[(size_t) l].size(); ++i)
                if (const auto b = beats[(size_t) l][i]; b < maxBeats)
                {
                    juce::String t (juce::roundToInt (b * 12.0));
                    if (const auto v = juce::jlimit (1, 127, juce::roundToInt (velocityOf (l, i) * 127.0f)); v < 127)
                        t << "~" << v;
                    at.add (t);
                }
            if (! at.isEmpty())
                lanes.add (juce::String (l) + ":" + at.joinIntoString (","));
        }
        return juce::String (lengthBeats, 4) + ";" + juce::String (beatsPerBar, 4) + ";" + lanes.joinIntoString ("|");
    }

    void Rhythm::add (int lane, double beat, float velocity)
    {
        if (lane < 0 || lane >= numLanes)
            return;
        auto& b = beats[(size_t) lane];
        auto& v = velocities[(size_t) lane];
        v.resize (b.size(), 1.0f);
        const auto at = (size_t) (std::upper_bound (b.begin(), b.end(), beat) - b.begin());
        b.insert (b.begin() + (std::ptrdiff_t) at, beat);
        v.insert (v.begin() + (std::ptrdiff_t) at, juce::jlimit (0.0f, 1.0f, velocity));
    }

    Rhythm Rhythm::decode (const juce::String& text)
    {
        Rhythm r;
        const auto parts = juce::StringArray::fromTokens (text, ";", {});
        if (parts.size() < 3)
            return r;
        r.lengthBeats = juce::jmax (0.25, parts[0].getDoubleValue());
        r.beatsPerBar = juce::jmax (0.25, parts[1].getDoubleValue());
        for (const auto& lane : juce::StringArray::fromTokens (parts[2], "|", {}))
        {
            const auto l = lane.upToFirstOccurrenceOf (":", false, false).getIntValue();
            if (l < 0 || l >= numLanes)
                continue;
            for (const auto& t : juce::StringArray::fromTokens (lane.fromFirstOccurrenceOf (":", false, false), ",", {}))
                r.add (l, t.upToFirstOccurrenceOf ("~", false, false).getIntValue() / 12.0,
                       t.containsChar ('~') ? juce::jlimit (1, 127, t.fromFirstOccurrenceOf ("~", false, false).getIntValue()) / 127.0f : 1.0f);
        }
        return r;
    }

    Rhythm rhythmOf (const Groove& g, const Map& layout)
    {
        Rhythm r;
        r.lengthBeats = g.lengthBeats;
        r.beatsPerBar = g.beatsPerBar();
        for (const auto& h : g.hits)
        {
            if (h.beat >= Rhythm::maxBeats || h.note < 0 || h.note > 127)
                continue;
            if (const auto lane = laneOf (synth::drums::notemap::slotOf (layout, h.note)); lane >= 0)
                r.add (lane, h.beat, h.velocity);
        }
        return r;
    }

    Rhythm firstBars (const Rhythm& r, double lengthBeats)
    {
        Rhythm out;
        out.lengthBeats = lengthBeats;
        out.beatsPerBar = r.beatsPerBar;
        for (int l = 0; l < numLanes; ++l)
            for (size_t i = 0; i < r.beats[(size_t) l].size(); ++i)
                if (r.beats[(size_t) l][i] < lengthBeats)
                    out.add (l, r.beats[(size_t) l][i], r.velocityOf (l, i));
        return out;
    }

    Rhythm searchRhythm (const Rhythm& r)
    {
        return firstBars (r, juce::jmin (r.lengthBeats, searchBars * r.beatsPerBar));
    }

    //==============================================================================
    // FIND SIMILAR with a beat (0.98.0).
    namespace
    {
        struct Note { double at; float weight; };   // weight: 1, a ghost note ghostWeight
        constexpr float ghostWeight = 0.35f;
        // The parts compared: kick, snare, the riding hand (hi-hat and ride as one), toms, crashes.
        enum Part { kickPart, snarePart, handPart, tomPart, crashPart, numParts };
        constexpr int groupOfPart[numParts] { 0, 0, 1, 2, 2 };   // kick + snare, the hand, the rest
        constexpr int numGroups = 3;

        // A rhythm's notes by part, once: each part's notes within its loop, in order, merged under a 48th of a beat
        // (the louder kept), ghosts marked against that part's loudest.
        struct Prepared
        {
            double length = 0.0;
            std::array<std::vector<Note>, numParts> parts;
        };

        Prepared prepare (const Rhythm& r)
        {
            Prepared p;
            p.length = r.lengthBeats;
            for (int part = 0; part < numParts; ++part)
            {
                std::vector<std::pair<double, float>> hits;
                const auto take = [&] (Lane lane)
                {
                    const auto& beats = r.beats[(size_t) lane];
                    for (size_t i = 0; i < beats.size(); ++i)
                        if (beats[i] >= 0.0 && beats[i] < r.lengthBeats)
                            hits.push_back ({ beats[i], r.velocityOf ((int) lane, i) });
                };
                switch (part)
                {
                    case kickPart:  take (Lane::kick); break;
                    case snarePart: take (Lane::snare); break;
                    case handPart:  take (Lane::hats); take (Lane::ride); break;
                    case tomPart:   take (Lane::toms); break;
                    default:        take (Lane::crash); break;
                }
                std::sort (hits.begin(), hits.end());
                std::vector<std::pair<double, float>> kept;
                for (const auto& h : hits)
                    if (kept.empty() || h.first - kept.back().first > 1.0 / 48.0)
                        kept.push_back (h);
                    else
                        kept.back().second = juce::jmax (kept.back().second, h.second);
                auto loudest = 0.0f;
                for (const auto& h : kept)
                    loudest = juce::jmax (loudest, h.second);
                for (const auto& h : kept)
                    p.parts[(size_t) part].push_back ({ h.first, h.second < 0.55f * loudest ? ghostWeight : 1.0f });
            }
            return p;
        }

        // A part's notes in [start - tolerance, start + length) of a looped, stretched (`scale`) rhythm, from
        // `start`, in order; their weight.
        double window (const std::vector<Note>& notes, double loopLength, double scale, double start, double length,
                       std::vector<Note>& out)
        {
            out.clear();
            auto weight = 0.0;
            if (notes.empty() || loopLength <= 0.0)
                return 0.0;
            const auto from = start - beatTolerance, to = start + length;
            for (auto cycle = std::floor (from / loopLength) * loopLength; cycle < to; cycle += loopLength)
                for (const auto& n : notes)
                {
                    const auto t = cycle + n.at * scale;
                    if (t < from)
                        continue;
                    if (t >= to)
                        break;
                    out.push_back ({ t - start, n.weight });
                    weight += n.weight;
                }
            return weight;
        }

        // Matched weight between two parts' notes, both in order (nearest pairs first, one to one).
        double matched (const std::vector<Note>& a, const std::vector<Note>& b)
        {
            if (a.empty() || b.empty())
                return 0.0;
            struct Pair { double distance; unsigned i, j; };
            thread_local std::vector<Pair> pairs;
            pairs.clear();
            size_t j0 = 0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                while (j0 < b.size() && b[j0].at < a[i].at - beatTolerance - 1.0e-9)
                    ++j0;
                for (auto j = j0; j < b.size() && b[j].at <= a[i].at + beatTolerance + 1.0e-9; ++j)
                    pairs.push_back ({ std::abs (a[i].at - b[j].at), (unsigned) i, (unsigned) j });
            }
            if (pairs.empty())
                return 0.0;
            std::sort (pairs.begin(), pairs.end(), [] (const Pair& x, const Pair& y) { return x.distance < y.distance; });
            thread_local std::vector<char> usedA, usedB;
            usedA.assign (a.size(), 0);
            usedB.assign (b.size(), 0);
            auto m = 0.0;
            for (const auto& p : pairs)
                if (! usedA[p.i] && ! usedB[p.j])
                {
                    usedA[p.i] = usedB[p.j] = 1;
                    // Fully the same within a 48th of a beat (a player's looseness, 10 ms at 120), then less to half at the edge.
                    const auto credit = p.distance <= beatTolerance * 0.5 ? 1.0 : 1.0 - (p.distance / beatTolerance - 0.5);
                    m += credit * 0.5 * (a[p.i].weight + b[p.j].weight);
                }
            return m;
        }
    }

    double matchBeat (const Rhythm& query, const Rhythm& groove, const BeatInfo& qi, const BeatInfo& gi)
    {
        if (query.isEmpty() || groove.isEmpty())
            return 0.0;
        const auto length = query.lengthBeats;
        if (length <= 0.0 || groove.lengthBeats <= 0.0)
            return 0.0;

        // The beat's own notes (from its start), and the groove's, by part.
        const auto q = prepare (query);
        double qWeight[numGroups] {};
        for (int part = 0; part < numParts; ++part)
            for (const auto& n : q.parts[(size_t) part])
                qWeight[groupOfPart[part]] += n.weight;
        const auto g = prepare (groove);

        constexpr double groupWeights[numGroups] { kickSnareWeight, handWeight, otherWeight };
        thread_local std::vector<Note> here;
        auto best = 0.0;
        for (const auto scale : { 1.0, 2.0, 0.5 })
        {
            // Tried from each bar line (at half time, from each half of a groove's bar: a bar of the beat).
            const auto step = groove.beatsPerBar * juce::jmin (1.0, scale);
            const auto loopLength = groove.lengthBeats * scale;
            if (step < 0.5 || loopLength < 0.5)
                continue;
            auto bestHere = 0.0;
            for (auto start = 0.0; start < loopLength - 1.0e-9; start += step)
            {
                double m[numGroups] {}, w[numGroups] {};
                for (int part = 0; part < numParts; ++part)
                {
                    const auto group = groupOfPart[part];
                    w[group] += window (g.parts[(size_t) part], loopLength, scale, start, length, here);
                    m[group] += matched (q.parts[(size_t) part], here);
                }
                auto score = 0.0;
                for (int k = 0; k < numGroups; ++k)
                {
                    const auto total = qWeight[k] + w[k];
                    score += groupWeights[k] * (total <= 0.0 ? 1.0 : 2.0 * m[k] / total);
                }
                bestHere = juce::jmax (bestHere, score);
            }
            if (scale != 1.0)
                bestHere *= 0.85;
            if (std::abs (query.beatsPerBar - groove.beatsPerBar) > 1.0e-6)
                bestHere *= 0.75;
            if (qi.bpmKnown && gi.bpmKnown && qi.bpm > 0.0 && gi.bpm > 0.0)
                bestHere *= 1.0 - 0.1 * juce::jmin (1.0, std::abs (std::log2 (qi.bpm / (gi.bpm * scale))));
            best = juce::jmax (best, bestHere);
        }
        if (qi.feelKnown && gi.feelKnown && qi.feel != gi.feel)
            best *= 0.9;
        return best;
    }
}
