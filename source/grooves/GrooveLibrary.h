// THE GROOVE PLAYER (PR7-D 0.4.0): the player's own groove folders ("linked folders"), every MIDI file in them read
// once in the background (and remembered between sessions), and the browser's queries: a folder as a filter (with
// or without its subfolders), text, favourites, sorting. Kept in the presets folder's "Grooves.xml", shared by every
// PR7-D: the grooves are on the computer, not in a song.
#pragma once

#include "Groove.h"
#include "Rhythm.h"

#include <juce_events/juce_events.h>

#include <map>
#include <set>
#include <mutex>

namespace grooves
{
    // What the browser lists for a groove (its hits are read again when it's played or dragged).
    struct Entry
    {
        juce::File file;
        int folder = 0;              // which linked folder it's in (0.96.0: the deepest, when linked folders nest)
        int layout = 1;              // 0.96.0: the layout its notes were read as (notemap::Layout; for PR7-S too)
        juce::String name;
        juce::String family;         // the folder it's in, by name ("Funky 16ths 102 BPM")
        double bpm = 120.0;
        bool bpmKnown = false;
        int numerator = 4, denominator = 4;
        int bars = 1;
        PowerHand hand = PowerHand::none;
        float intensity = 0.0f;
        int numHits = 0;
        Feel feel = Feel::straight;
        Part part = Part::beat;      // from the names (worked out when listed)
        std::shared_ptr<const Rhythm> rhythm;   // TAP TO FIND (0.6.0): its rhythm (shared: entries are copied a lot)
        float match = -1.0f;         // with FIND SIMILAR: how close, 0 to 1 (else -1)
        // 0.16.0: what a groove database says of it (none for plain MIDI files), each "Group:Value" ("Genre:Pop/Rock",
        // "Play Style:Double Kick", "Type:Half Time", "Power Hand:Ride Crash"), and its place in the pack's own order
        // (lower first; 0 for most).
        juce::StringArray tags;
        int priority = 0;
        bool fromDatabase = false;   // 0.62.0: a groove inside a groove database (its folders aren't on the disk)
        // 0.30.0: worked out once when the library lists it (null for an entry made elsewhere: worked out each time),
        // so the page's filters, counts, search and sorting don't redo them for every groove on every click.
        struct Cached
        {
            std::array<juce::StringArray, 7> values;   // valuesOf each Column
            juce::String haystack;                    // what the search looks in, lower case
        };
        std::shared_ptr<const Cached> cached;
        int nameRank = 0;   // its place by family then name (natural order), set with `cached` (0.33.2: out of it, so a
                            // scan listing new grooves as it goes only redoes the places)

        juce::StringArray tagged (const juce::String& group) const;   // the values of one group of its tags

        juce::String signature() const { return juce::String (numerator) + "/" + juce::String (denominator); }
        double lengthBeats() const noexcept { return bars * numerator * 4.0 / denominator; }
    };

    // THE FILTER COLUMNS (0.5.0; 0.16.0 as groove packs label their grooves): each groove's values in each, as text. A
    // groove can have several in a column (TYPE: "Beat", "Straight", "Half Time", "Soft Hits"...) or none (GENRE and
    // PLAY STYLE come only from groove databases).
    // - GENRE, PLAY STYLE: the database's labels.
    // - TYPE: the database's; a MIDI file's from its notes and names: Straight or Swing (FEEL), and Beat, Fill or Ending.
    // - TIME: the time signature. POWER HAND: the database's, else ours from the notes.
    // - TEMPO: in steps of 20 BPM. SECTION: from the names (Intro, Verse, Chorus...): our own, as before.
    enum class Column { genre, playStyle, type, time, hand, tempo, section };
    inline constexpr int numColumns = 7;
    static_assert (std::tuple_size_v<decltype (Entry::Cached::values)> == numColumns);
    inline const juce::StringArray columnNames { "GENRE", "PLAY STYLE", "TYPE", "TIME", "POWER HAND", "TEMPO", "SECTION" };
    inline constexpr std::array<bool, numColumns> shownByDefault { true, true, true, true, true, false, false };
    juce::StringArray valuesOf (const Entry&, Column);
    // The same, without a copy when the entry has them cached (`scratch` holds them when it hasn't).
    const juce::StringArray& valuesIn (const Entry&, Column, juce::StringArray& scratch);
    // Works out each entry's `cached` (the library does it whenever it lists them).
    // keepValues (0.33.1): entries already worked out keep their values and search text (only their places by name redone).
    void cacheEntries (std::vector<Entry>&, bool keepValues = false);
    juce::String valueOf (const Entry&, Column);   // its values, joined (", ")
    // The order a column lists the values it knows (others follow, alphabetically; TIME, simplest first).
    juce::StringArray orderOf (Column);
    juce::StringArray sortedValues (Column, juce::StringArray values);

    // Values chosen in each column (a groove passes with any of them) and values excluded (it passes with none of them);
    // the columns together (it passes them all).
    struct Filters
    {
        std::array<juce::StringArray, numColumns> include, exclude;
        bool isEmpty() const noexcept
        {
            return std::all_of (include.begin(), include.end(), [] (const auto& a) { return a.isEmpty(); })
                && std::all_of (exclude.begin(), exclude.end(), [] (const auto& a) { return a.isEmpty(); });
        }
        bool passes (const Entry& e) const
        {
            for (int c = 0; c < numColumns; ++c)
            {
                const auto& in = include[(size_t) c];
                const auto& out = exclude[(size_t) c];
                if (in.isEmpty() && out.isEmpty())
                    continue;
                juce::StringArray scratch;
                const auto& values = valuesIn (e, (Column) c, scratch);
                // TYPE's values describe different things at once (how it's felt, what it is, how hard): every one
                // chosen must be there. The other columns: any one.
                if (c == (int) Column::type)
                {
                    if (! std::all_of (in.begin(), in.end(), [&values] (const juce::String& v) { return values.contains (v); }))
                        return false;
                }
                else if (! in.isEmpty() && ! std::any_of (values.begin(), values.end(), [&in] (const juce::String& v) { return in.contains (v); }))
                    return false;
                if (std::any_of (values.begin(), values.end(), [&out] (const juce::String& v) { return out.contains (v); }))
                    return false;
            }
            return true;
        }
    };

    // 0.62.0: a listing of the grooves, made once each time the list changes (in the scanner's thread) and shared,
    // never copied: with 100,000 grooves a copy for each click was a twentieth of a second, and the page's counts and
    // folders were worked out again on every click. Besides the grooves: what the page asks of them all the time.
    struct Catalogue
    {
        std::vector<Entry> entries;
        std::vector<juce::String> paths;   // each groove's full path
        // 0.86.0: the same paths and each groove's search text as plain bytes (paths case-folded on Windows, where
        // paths compare without case; the text lower case), so a click's folder and search checks over 100,000
        // grooves compare bytes, not juce::Strings (whose UTF-8 is walked a character at a time: ~20 ms a click).
        std::vector<std::string> pathKeys, searchText;
        // Every value each filter column has among them, in the column's order (sortedValues), and each groove's
        // values as numbers into it: entry i's in column c are ids[c][first[c][i]] up to ids[c][first[c][i + 1]].
        std::array<juce::StringArray, numColumns> values;
        std::array<std::vector<int>, numColumns> first;
        std::array<std::vector<int>, numColumns> ids;
        // Inside groove databases (folders that aren't on the disk): each folder's subfolders, by the folder's full
        // path; a database's own top folders are listed under the folder the database file is in too (the browser
        // shows them there). Worked out from the grooves' paths, so the browser never opens a database to list them.
        std::map<juce::String, std::vector<juce::File>> databaseFolders;
        std::vector<juce::File> packs;   // the folder right inside each groove database (getPacks), by name

        template <typename Fn> void forEachValueId (size_t entry, int column, Fn&& fn) const
        {
            const auto& f = first[(size_t) column];
            const auto& v = ids[(size_t) column];
            for (int k = f[entry]; k < f[entry + 1]; ++k)
                fn (v[(size_t) k]);
        }
    };
    // Makes one (the entries cached first: cacheEntries).
    std::shared_ptr<const Catalogue> makeCatalogue (std::vector<Entry>&&);
    // Lets go of one: when it's the last hold, it's freed on a thread of its own (100,000 grooves took a third of a
    // second to free: on the window's thread, a freeze each time the list was replaced, twice a second while reading).
    void letGo (std::shared_ptr<const Catalogue>&&);
    // Whether a full path is `folder` itself or inside it (by the text: no disk, no copies), and whether it's directly
    // in it.
    bool pathIsIn (const juce::String& path, const juce::String& folder);
    bool pathIsDirectlyIn (const juce::String& path, const juce::String& folder);
    // 0.86.0: the same on Catalogue::pathKeys: `folderKey` from pathKey (folder's full path).
    std::string pathKey (const juce::String& path);
    bool keyIsIn (const std::string& path, const std::string& folderKey) noexcept;
    bool keyIsDirectlyIn (const std::string& path, const std::string& folderKey) noexcept;
    // 0.86.0: a set of Filters as the catalogue's value numbers, for a quick check of many grooves.
    struct FilterIds
    {
        FilterIds (const Catalogue&, const Filters&);
        bool active = false;
        bool passes (const Catalogue&, size_t entry) const;
    private:
        std::array<std::vector<int>, numColumns> include, exclude;
        std::array<bool, numColumns> impossible {};   // TYPE asks for a value the library hasn't: nothing passes
    };

    // 0.96.0: a folder's NOTE MAP choice: a layout (notemap::Layout as a number) or AUTOMATIC (each groove's own, worked
    // out from it: detectLayout).
    inline constexpr int autoMap = -1;

    struct LinkedFolder
    {
        juce::File folder;
        // Which drum each note in its files is ("FILES' MAP"): groove packs are written for different layouts.
        // 0.96.0: `automatic` (the default, and every folder linked before): each groove's own; else `layout`.
        synth::drums::notemap::Layout layout = synth::drums::notemap::Layout::grooveLibrary;
        bool automatic = true;
        int mapChoice() const noexcept { return automatic ? autoMap : (int) layout; }
        bool user = false;       // 0.16.0: the USER MIDI folder (PR7-D's own, in the presets folder: files dropped in)
        bool excluded = false;   // 0.16.0: left out of searches and filters (listed only when browsing inside it)
    };

    enum class Sort { name, songTempo, songSignature };
    inline const juce::StringArray sortNames { "Name", "Nearest Song Tempo", "Song Time Signature First" };
    // 0.16.0: the sorting ticks, together: the song's time signature first, then nearest the song's tempo, then the
    // packs' own order (simplest first: a database's priority, else the gentler groove), then by folder and name.
    struct SortOrder
    {
        bool priority = false, songTempo = false, songSignature = false;
        SortOrder() = default;
        SortOrder (Sort s) : songTempo (s == Sort::songTempo), songSignature (s == Sort::songSignature) {}
        bool operator== (const SortOrder& o) const noexcept
        {
            return priority == o.priority && songTempo == o.songTempo && songSignature == o.songSignature;
        }
    };

    class Library final : public juce::ChangeBroadcaster
    {
    public:
        // `settings`: where the folders, favourites and the preview's settings are kept; `index`: what was read (listed
        // by loadIndex, not here: every PR7-D in a song makes a Library, most never open GROOVES).
        Library (juce::File settings, juce::File index);
        ~Library() override;

        // THE FOLDERS. Adding or removing one, or changing its map, reads the folders again (in the background).
        const std::vector<LinkedFolder>& getFolders() const noexcept { return folders; }
        bool addFolder (const juce::File&);
        void removeFolder (int);
        void setLayout (int folder, synth::drums::notemap::Layout);   // a fixed map for a linked folder (setFolderMap)
        // 0.96.0: THE NOTE MAP OF ANY FOLDER: a linked folder or one inside it (a pack), AUTOMATIC or a layout, for its
        // grooves and those in the folders under it that have none of their own (the deepest choice wins). Before
        // 0.96.0 a pack's menu set the whole linked folder's map.
        void setFolderMap (const juce::File& folder, int map);
        void clearFolderMap (const juce::File& folder);   // a folder inside a linked one: its parent's choice again
        std::optional<int> folderMapOn (const juce::File& folder) const;   // set on that very folder (none: inherited)
        struct MapChoice
        {
            int map = autoMap;
            juce::File setOn;   // the folder it's set on (none: AUTOMATIC by default, outside the linked folders)
        };
        MapChoice mapChoiceFor (const juce::File& fileOrFolder) const;
        int folderOfFile (const juce::File&) const;   // the deepest linked folder it's in (-1: none)
        // 0.96.0: A GROOVE READ WITH ITS MAP: its folder's choice (AUTOMATIC outside the linked folders), worked out
        // from the groove when AUTOMATIC; `custom` and `root` for CUSTOM and ROOT. Everything that plays or places a
        // groove reads it so (ParagonX1AudioProcessor::readGroove).
        std::optional<Groove> readGroove (const juce::File&, const synth::drums::notemap::Map& custom, int root) const;
        void resolveMap (Groove&, const synth::drums::notemap::Map& custom, int root) const;
        bool getSubfolders() const noexcept { return subfolders; }
        void setSubfolders (bool);
        // How a folder's files' notes become drums: its map (CUSTOM: the plugin's own, `custom`; ROOT from `root`).
        synth::drums::notemap::Map layoutFor (int folder, const synth::drums::notemap::Map& custom, int root) const;

        // THE USER MIDI FOLDER (0.16.0): PR7-D's own (made if missing), always listed, last; files dropped onto it (or a
        // folder inside it) are copied in and read. Not removed with removeFolder.
        void setUserFolder (const juce::File&);
        int getUserFolder() const noexcept;   // its index (-1: none)
        int addToUserFolder (const juce::StringArray& files, const juce::File& into);   // how many MIDI files copied
        // Left out of searches and filters (0.16.0, any folder): its grooves listed only when browsing inside it.
        void setExcluded (int folder, bool);
        // Whether a folder's MIDI files on disk differ from what was read (a quick look: how many, and none newer than
        // the last check): the USER MIDI folder's, which files are dropped into from outside.
        bool needsSync (int folder) const;
        // The groove packs (the folder inside each groove database) among what's listed.
        std::vector<juce::File> getPacks() const;

        // What was read last time, listed at once (once; a scan brings it up to date). The page calls it on opening.
        void loadIndex();

        // READING. scan() starts reading in the background (listeners hear when it's done, and as it goes): it lists
        // what was read before at once, then checks the folders for new or changed files, reading only those.
        // `onlyIfNeeded` (0.15.2, the page opening): not if this DAW session has checked these folders already, with
        // this index (every PR7-D in a song shares that: only the first checks). scanNow() checks on this thread.
        void scan (bool onlyIfNeeded = false);
        void scanNow();
        bool isScanning() const noexcept { return scanning.load(); }
        // 0.33.1: how often a scan puts what it has read anew into the list (milliseconds; tests set 0: after each file).
        static inline std::atomic<double> showFreshEveryMs { 500.0 };
        int getNumScanned() const noexcept { return scanned.load(); }   // files read anew (not known from before)
        int getNumLooked() const noexcept { return looked.load(); }     // 0.33.2: files the scan has come to so far
        // 0.33.2: the folder the page shows: a scan walks it first. hasUnlisted: whether it has MIDI files the list
        // hasn't (the first `upTo` looked at): the page checks it on opening a folder, and scans (again) with it first.
        void setFocus (const juce::File&);
        juce::File getFocus() const;
        bool hasUnlisted (const juce::File& folder, int upTo = 5000) const;
        // 0.70.1: a macOS companion file ("._name.mid", one beside every file in a zip made on a Mac): never a groove.
        void rememberNotGrooves (const std::map<juce::String, juce::String>& paths);
        static bool isMacCompanion (const juce::File& f) { return f.getFileName().startsWith ("._"); }

        // THE GROOVES (a copy: safe while the scan replaces them).
        std::vector<Entry> getEntries() const;
        // 0.62.0: the listing itself, shared (no copy; it never changes: a new list is a new catalogue).
        std::shared_ptr<const Catalogue> getCatalogue() const;
        int getNumEntries() const;
        // 0.54.0: goes up each time the list of grooves changes (what's learned from them is learned again).
        int getGeneration() const noexcept { return generation.load(); }

        // THE BROWSER: the grooves in `within` (nothing: everywhere; a folder: its files, and its subfolders' if
        // SUBFOLDERS is on) whose name or folder has every word of `text`, favourites only if asked, sorted.
        // FIND SIMILAR (0.6.0's TAP TO FIND; 0.98.0: beats only): with `similar`, every groove gets its matchBeat to the
        // beat searched with (its first bars, tempo and feel), and the list is sorted by it, closest first (instead of
        // `sort`).
        struct SimilarSearch
        {
            Rhythm rhythm;
            BeatInfo info;
        };
        std::vector<Entry> query (const juce::File& within, const juce::String& text, bool favouritesOnly, SortOrder sort,
                                  double songBpm, int songNumerator, int songDenominator, const Filters& filters = {},
                                  const SimilarSearch* similar = nullptr) const;
        // 0.62.0: the same without copying the grooves: which of the catalogue's (by index, in order), and with a
        // FIND SIMILAR each one's match (else empty).
        struct Found
        {
            std::shared_ptr<const Catalogue> catalogue;
            std::vector<int> rows;
            std::vector<float> match;
        };
        Found find (const juce::File& within, const juce::String& text, bool favouritesOnly, SortOrder sort,
                    double songBpm, int songNumerator, int songDenominator, const Filters& filters = {},
                    const SimilarSearch* similar = nullptr) const;

        // FAVOURITES.
        bool isFavourite (const juce::File&) const;
        void setFavourite (const juce::File&, bool);

        // THE PREVIEW's settings, kept with the rest.
        struct Preview
        {
            bool songTempo = true;            // the song's tempo (else each groove's own)
            TempoFactor factor = TempoFactor::normal;
            float velocity = 1.0f;            // 0.25 to 1.75: every hit's velocity scaled
            bool forThisKit = true;           // dragged out: on this kit's notes (else as the file has them)
            Sort sort = Sort::name;           // (before 0.16.0: one choice; read into sortOrder)
            SortOrder sortOrder;
            // 0.16.0: which filter columns and result columns show (by name: "GENRE", "NAME"...); empty: the defaults.
            juce::StringArray filterColumns, resultColumns;
        };
        Preview getPreview() const noexcept { return preview; }
        void setPreview (const Preview&);

        // Read no more than this (a whole drive linked by mistake). 100,000 until 0.70.1: a library that size never
        // finished listing, so every folder opened looked as if it had new files.
        static constexpr int maxFiles = 500000;

    private:
        void load();
        void save() const;
        void read (const std::atomic<bool>* stop, bool check);
        juce::String foldersChecked() const;
        bool checkedThisSessionAlready() const;
        void stopScan();   // the folders are only changed with no scan running
        class Scanner;

        juce::File settingsFile, indexFile;
        std::vector<LinkedFolder> folders;
        struct FolderMap { juce::File folder; int map = autoMap; };
        std::vector<FolderMap> folderMaps;   // 0.96.0: choices on folders inside the linked ones
        bool subfolders = true;
        juce::StringArray favourites;   // full paths, sorted
        juce::Time lastChecked;         // the last check of the folders finished (needsSync)
        Preview preview;

        std::atomic<bool> indexLoaded { false };   // set by a scan too
        mutable std::mutex lock;        // guards catalogue
        std::shared_ptr<const Catalogue> catalogue = std::make_shared<const Catalogue>();
        void publish (std::vector<Entry>&&);   // the new list as the catalogue (made outside the lock)
        std::atomic<int> generation { 0 };
        // 0.31.0: each groove's match for the last FIND SIMILAR (filters and folders clicked during one ask again).
        mutable juce::String matchKey;
        mutable std::map<juce::String, float> matchScores;
        // 0.86.0: the whole catalogue in find's order (no FIND SIMILAR), kept for the catalogue and sort it was made
        // for: a click picks its rows from it instead of sorting them (100,000 grooves: 12 ms a click).
        struct Order
        {
            // (watched, not held: holding it would free 100,000 old grooves on the window's thread when replaced)
            std::weak_ptr<const Catalogue> catalogue;
            SortOrder sortOrder;
            double songBpm = 0.0;                        // (0 / 0 / 0 unless its sort uses them)
            int songNumerator = 0, songDenominator = 0;
            double lastSongBpm = 120.0;                  // the song's when it was made (publish makes the next with them)
            int lastSongNumerator = 4, lastSongDenominator = 4;
            std::vector<int> rows;
            bool fits (const std::shared_ptr<const Catalogue>&, SortOrder, double, int, int) const;
        };
        static Order makeOrder (const std::shared_ptr<const Catalogue>&, SortOrder, double songBpm, int songNumerator,
                                int songDenominator);
        mutable Order order;   // guarded by `lock`
        std::atomic<bool> scanning { false };
        std::atomic<int> scanned { 0 }, looked { 0 };
        mutable std::mutex focusLock;
        juce::File focus;
        // 0.70.1: MIDI files a scan found that aren't grooves (no notes, not MIDI): kept in the index ("N") by their
        // stamp so they aren't read again, and not "unlisted" for hasUnlisted (every folder opened rescanned).
        std::set<juce::String> notGrooves;   // (guarded by focusLock)
        std::unique_ptr<Scanner> scanner;
    };
}
