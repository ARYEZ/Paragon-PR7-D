#include "GrooveLibrary.h"

#include <thread>
#include "grooves/GrooveDatabase.h"

#include <map>
#include <mutex>
#include <set>

namespace grooves
{
    namespace
    {
        using synth::drums::notemap::Layout;

        // What was read from a file, kept with what it was read as (so a changed file, or folder map, is read again),
        // and the index's format ("2": with FEEL, 0.5.0; "3": with the rhythm, 0.6.0; "4": the rhythm's velocities and
        // the clap as a snare, 0.31.0; anything older is read again, once).
        juce::String stamp (const juce::File& f, int mapChoice)
        {
            // (0.58.0: GROOVE LIBRARY's notes became the owner's full map: its folders read again once, ":2".)
            // (0.63.0: "5:", read again once: tempos from names over a file's default 120, lengths to a file's own end.)
            // (0.96.0: "6:", read again once: each groove's own map (AUTOMATIC: -1), lengths from note tracks only.)
            return "6:" + juce::String (f.getSize()) + ":" + juce::String (f.getLastModificationTime().toMilliseconds()) + ":"
                   + juce::String (mapChoice) + (mapChoice == (int) Layout::grooveLibrary ? ":2" : "");
        }

        std::unique_ptr<juce::XmlElement> toXml (const Entry& e, const juce::String& key)
        {
            auto x = std::make_unique<juce::XmlElement> ("G");
            x->setAttribute ("path", e.file.getFullPathName());
            x->setAttribute ("stamp", key);
            x->setAttribute ("bpm", e.bpm);
            x->setAttribute ("bpmKnown", e.bpmKnown ? 1 : 0);
            x->setAttribute ("num", e.numerator);
            x->setAttribute ("den", e.denominator);
            x->setAttribute ("bars", e.bars);
            x->setAttribute ("hand", (int) e.hand);
            x->setAttribute ("intensity", (double) e.intensity);
            x->setAttribute ("hits", e.numHits);
            x->setAttribute ("feel", (int) e.feel);
            if (e.rhythm != nullptr)
                x->setAttribute ("rhythm", e.rhythm->encode());
            if (! e.tags.isEmpty())
                x->setAttribute ("tags", e.tags.joinIntoString ("|"));
            if (e.priority != 0)
                x->setAttribute ("prio", e.priority);
            x->setAttribute ("map", e.layout);   // 0.96.0: the layout its notes were read as
            return x;
        }

        Entry fromXml (const juce::XmlElement& x)
        {
            Entry e;
            e.file = juce::File (x.getStringAttribute ("path"));
            e.bpm = x.getDoubleAttribute ("bpm", 120.0);
            e.bpmKnown = x.getIntAttribute ("bpmKnown") != 0;
            e.numerator = x.getIntAttribute ("num", 4);
            e.denominator = x.getIntAttribute ("den", 4);
            e.bars = x.getIntAttribute ("bars", 1);
            e.hand = (PowerHand) juce::jlimit (0, powerHandNames.size() - 1, x.getIntAttribute ("hand"));
            e.intensity = (float) x.getDoubleAttribute ("intensity");
            e.numHits = x.getIntAttribute ("hits");
            e.feel = (Feel) juce::jlimit (0, feelNames.size() - 1, x.getIntAttribute ("feel"));
            e.rhythm = std::make_shared<const Rhythm> (Rhythm::decode (x.getStringAttribute ("rhythm")));
            e.tags = juce::StringArray::fromTokens (x.getStringAttribute ("tags"), "|", "");
            e.tags.removeEmptyStrings();
            e.priority = x.getIntAttribute ("prio");
            e.layout = juce::jlimit (0, synth::drums::notemap::layoutNames.size() - 1, x.getIntAttribute ("map", 1));
            return e;
        }

        Entry entryOf (const Groove& g, int folder, const synth::drums::notemap::Map& layout)
        {
            Entry e;
            e.file = g.file;
            e.folder = folder;
            e.name = g.name;
            e.family = g.file.getParentDirectory().getFileName();
            e.bpm = g.bpm;
            e.bpmKnown = g.bpmKnown;
            e.numerator = g.numerator;
            e.denominator = g.denominator;
            e.bars = g.bars;
            e.hand = g.hand;
            e.intensity = g.intensity;
            e.numHits = (int) g.hits.size();
            e.feel = g.feel;
            e.rhythm = std::make_shared<const Rhythm> (rhythmOf (g, layout));
            e.layout = (int) g.layout;
            return e;
        }
    }

    namespace
    {
        // 0.15.2: what this DAW session has already checked, by index file: the folders and maps checked, and the
        // index as that check left it. Every PR7-D in a song shares it, so only the first checks the folders.
        std::mutex sessionLock;
        std::map<juce::String, juce::String> checkedThisSession;

        juce::String indexStamp (const juce::File& index)
        {
            return juce::String (index.getSize()) + ":" + juce::String (index.getLastModificationTime().toMilliseconds());
        }
    }

    juce::String Library::foldersChecked() const
    {
        juce::String s (subfolders ? "1" : "0");
        for (const auto& f : folders)
            s << "|" << f.folder.getFullPathName() << ":" << f.mapChoice();
        for (const auto& m : folderMaps)   // (0.96.0)
            s << "|" << m.folder.getFullPathName() << "=" << m.map;
        return s;
    }

    class Library::Scanner final : public juce::Thread
    {
    public:
        Scanner (Library& l, bool c) : juce::Thread ("PR7-D grooves"), library (l), check (c) {}
        ~Scanner() override { stopThread (10000); }
        void run() override
        {
            library.read (&stop, check);
            library.scanning = false;
            library.sendChangeMessage();
        }
        void signalStop() { stop = true; signalThreadShouldExit(); }

    private:
        Library& library;
        bool check;
        std::atomic<bool> stop { false };
    };

    Library::Library (juce::File settings, juce::File index) : settingsFile (std::move (settings)), indexFile (std::move (index))
    {
        load();
    }

    void Library::loadIndex()
    {
        if (indexLoaded)
            return;
        indexLoaded = true;
        if (const auto xml = juce::XmlDocument::parse (indexFile))
        {
            std::vector<Entry> known;
            for (const auto* x : xml->getChildWithTagNameIterator ("G"))
            {
                auto e = fromXml (*x);
                if (const auto f = folderOfFile (e.file); f >= 0)   // (0.96.0: the deepest)
                {
                    e.folder = f;
                    e.name = e.file.getFileNameWithoutExtension();
                    e.family = e.file.getParentDirectory().getFileName();
                    e.part = partOf (e.file);
                    known.push_back (e);
                }
            }
            cacheEntries (known);
            publish (std::move (known));
        }
    }

    Library::~Library()
    {
        stopScan();
    }

    void Library::load()
    {
        const auto xml = juce::XmlDocument::parse (settingsFile);
        if (xml == nullptr)
            return;
        subfolders = xml->getBoolAttribute ("subfolders", true);
        // 0.96.0: folders linked before (no "version" 2) come back AUTOMATIC: one map for a whole linked folder played
        // its packs written for other layouts as the wrong drums.
        const auto before096 = xml->getIntAttribute ("version", 1) < 2;
        for (const auto* f : xml->getChildWithTagNameIterator ("Folder"))
        {
            LinkedFolder linked;
            linked.folder = juce::File (f->getStringAttribute ("path"));
            linked.layout = (Layout) juce::jlimit (0, synth::drums::notemap::layoutNames.size() - 1, f->getIntAttribute ("map", (int) Layout::grooveLibrary));
            linked.automatic = before096 || f->getBoolAttribute ("auto", true);
            linked.user = f->getBoolAttribute ("user");
            linked.excluded = f->getBoolAttribute ("excluded");
            folders.push_back (linked);
        }
        for (const auto* f : xml->getChildWithTagNameIterator ("FolderMap"))
            folderMaps.push_back ({ juce::File (f->getStringAttribute ("path")),
                                    juce::jlimit (autoMap, synth::drums::notemap::layoutNames.size() - 1, f->getIntAttribute ("map", autoMap)) });
        for (const auto* f : xml->getChildWithTagNameIterator ("Favourite"))
            favourites.addIfNotAlreadyThere (f->getStringAttribute ("path"));
        favourites.sort (false);
        if (const auto* p = xml->getChildByName ("Preview"))
        {
            preview.songTempo = p->getBoolAttribute ("songTempo", true);
            preview.factor = (TempoFactor) juce::jlimit (0, tempoFactorNames.size() - 1, p->getIntAttribute ("factor", 1));
            preview.velocity = (float) juce::jlimit (0.25, 1.75, p->getDoubleAttribute ("velocity", 1.0));
            preview.forThisKit = p->getBoolAttribute ("forThisKit", true);
            preview.sort = (Sort) juce::jlimit (0, sortNames.size() - 1, p->getIntAttribute ("sort", 0));
            preview.sortOrder = SortOrder (preview.sort);   // before 0.16.0: the one choice
            if (p->hasAttribute ("sortPriority"))
            {
                preview.sortOrder.priority = p->getBoolAttribute ("sortPriority");
                preview.sortOrder.songTempo = p->getBoolAttribute ("sortTempo");
                preview.sortOrder.songSignature = p->getBoolAttribute ("sortSignature");
            }
            preview.filterColumns = juce::StringArray::fromTokens (p->getStringAttribute ("filterColumns"), ",", "");
            preview.filterColumns.removeEmptyStrings();
            preview.resultColumns = juce::StringArray::fromTokens (p->getStringAttribute ("resultColumns"), ",", "");
            preview.resultColumns.removeEmptyStrings();
        }
    }

    void Library::save() const
    {
        juce::XmlElement xml ("Grooves");
        xml.setAttribute ("version", 2);   // 0.96.0: "auto" on each folder, FolderMap choices
        xml.setAttribute ("subfolders", subfolders);
        for (const auto& f : folders)
        {
            auto* e = xml.createNewChildElement ("Folder");
            e->setAttribute ("path", f.folder.getFullPathName());
            // (PR7-S reads "map" for every groove in the folder: AUTOMATIC as GROOVE LIBRARY there, each groove's own
            // layout is in the index's "map".)
            e->setAttribute ("map", f.automatic ? (int) Layout::grooveLibrary : (int) f.layout);
            e->setAttribute ("auto", f.automatic);
            if (f.user)
                e->setAttribute ("user", true);
            if (f.excluded)
                e->setAttribute ("excluded", true);
        }
        for (const auto& m : folderMaps)
        {
            auto* e = xml.createNewChildElement ("FolderMap");
            e->setAttribute ("path", m.folder.getFullPathName());
            e->setAttribute ("map", m.map);
        }
        for (const auto& path : favourites)
            xml.createNewChildElement ("Favourite")->setAttribute ("path", path);
        auto* p = xml.createNewChildElement ("Preview");
        p->setAttribute ("songTempo", preview.songTempo);
        p->setAttribute ("factor", (int) preview.factor);
        p->setAttribute ("velocity", (double) preview.velocity);
        p->setAttribute ("forThisKit", preview.forThisKit);
        p->setAttribute ("sort", (int) preview.sort);
        p->setAttribute ("sortPriority", preview.sortOrder.priority);
        p->setAttribute ("sortTempo", preview.sortOrder.songTempo);
        p->setAttribute ("sortSignature", preview.sortOrder.songSignature);
        if (! preview.filterColumns.isEmpty())
            p->setAttribute ("filterColumns", preview.filterColumns.joinIntoString (","));
        if (! preview.resultColumns.isEmpty())
            p->setAttribute ("resultColumns", preview.resultColumns.joinIntoString (","));
        settingsFile.getParentDirectory().createDirectory();
        xml.writeTo (settingsFile);
    }

    bool Library::addFolder (const juce::File& folder)
    {
        if (! folder.isDirectory())
            return false;
        for (const auto& f : folders)
            if (f.folder == folder || folder.isAChildOf (f.folder))
                return false;   // already there (inside another, its files are listed already)
        stopScan();   // the folders change under it
        // Before the USER MIDI folder, which stays last.
        const auto at = ! folders.empty() && folders.back().user ? folders.end() - 1 : folders.end();
        folders.insert (at, { folder, Layout::grooveLibrary, true });
        save();
        scan();
        return true;
    }

    void Library::setUserFolder (const juce::File& folder)
    {
        folder.createDirectory();
        for (auto& f : folders)
            if (f.user)
            {
                if (f.folder == folder)
                    return;
                f.folder = folder;   // (the presets folder moved)
                save();
                return;
            }
        folders.push_back ({ folder, Layout::grooveLibrary, true, true, false });
        save();
    }

    int Library::getUserFolder() const noexcept
    {
        for (int i = 0; i < (int) folders.size(); ++i)
            if (folders[(size_t) i].user)
                return i;
        return -1;
    }

    int Library::addToUserFolder (const juce::StringArray& files, const juce::File& into)
    {
        const auto user = getUserFolder();
        if (user < 0)
            return 0;
        const auto& root = folders[(size_t) user].folder;
        const auto target = into == root || into.isAChildOf (root) ? into : root;
        target.createDirectory();
        auto copied = 0;
        for (const auto& path : files)
        {
            const juce::File source (path);
            if (source.isDirectory())
            {
                // A folder: its MIDI files, as a folder of the same name.
                const auto inside = target.getChildFile (source.getFileName());
                juce::StringArray found;
                for (const auto& item : juce::RangedDirectoryIterator (source, true, "*.mid;*.midi", juce::File::findFiles))
                    found.add (item.getFile().getFullPathName());
                for (const auto& f : found)
                {
                    const auto copy = inside.getChildFile (juce::File (f).getRelativePathFrom (source));
                    copy.getParentDirectory().createDirectory();
                    if (juce::File (f).copyFileTo (copy.getNonexistentSibling (false)))
                        ++copied;
                }
            }
            else if (source.hasFileExtension ("mid;midi") && source.copyFileTo (target.getChildFile (source.getFileName()).getNonexistentSibling (false)))
                ++copied;
        }
        if (copied > 0)
            scan();
        return copied;
    }

    void Library::setExcluded (int folder, bool on)
    {
        if (folder < 0 || folder >= (int) folders.size() || folders[(size_t) folder].excluded == on)
            return;
        folders[(size_t) folder].excluded = on;
        save();
        sendChangeMessage();
    }

    bool Library::needsSync (int folder) const
    {
        if (folder < 0 || folder >= (int) folders.size() || isScanning())
            return false;
        const auto& root = folders[(size_t) folder].folder;
        auto onDisk = 0;
        for (const auto& item : juce::RangedDirectoryIterator (root, true, "*.mid;*.midi", juce::File::findFiles))
        {
            ++onDisk;
            if (item.getModificationTime() > lastChecked)
                return true;   // added or changed since the last check
        }
        const auto now = getCatalogue();
        const auto rootPath = root.getFullPathName();
        const auto listed = std::count_if (now->paths.begin(), now->paths.end(), [&rootPath] (const juce::String& path) { return pathIsIn (path, rootPath); });
        return onDisk != (int) listed;
    }

    std::vector<juce::File> Library::getPacks() const
    {
        // A groove's path inside a database is <database file>/<pack>/...: the pack is the folder right inside the
        // database (0.62.0: worked out with the catalogue, in the background).
        return getCatalogue()->packs;
    }

    void Library::removeFolder (int index)
    {
        if (index < 0 || index >= (int) folders.size() || folders[(size_t) index].user)
            return;
        stopScan();
        folders.erase (folders.begin() + index);
        save();
        scan();
    }

    void Library::setLayout (int folder, Layout layout)
    {
        if (folder >= 0 && folder < (int) folders.size())
            setFolderMap (folders[(size_t) folder].folder, (int) layout);
    }

    void Library::setFolderMap (const juce::File& folder, int map)
    {
        map = juce::jlimit (autoMap, synth::drums::notemap::layoutNames.size() - 1, map);
        for (auto& f : folders)
            if (f.folder == folder)
            {
                if (f.mapChoice() == map)
                    return;
                stopScan();
                f.automatic = map == autoMap;
                if (map != autoMap)
                    f.layout = (Layout) map;
                save();
                scan();   // its grooves read again (their drums and power hands change)
                return;
            }
        if (folderOfFile (folder) < 0)
            return;   // not inside a linked folder
        for (auto& m : folderMaps)
            if (m.folder == folder)
            {
                if (m.map == map)
                    return;
                stopScan();
                m.map = map;
                save();
                scan();
                return;
            }
        stopScan();
        folderMaps.push_back ({ folder, map });
        save();
        scan();
    }

    void Library::clearFolderMap (const juce::File& folder)
    {
        const auto before = folderMaps.size();
        if (std::erase_if (folderMaps, [&folder] (const FolderMap& m) { return m.folder == folder; }) == 0 || before == 0)
            return;
        stopScan();
        save();
        scan();
    }

    std::optional<int> Library::folderMapOn (const juce::File& folder) const
    {
        for (const auto& f : folders)
            if (f.folder == folder)
                return f.mapChoice();
        for (const auto& m : folderMaps)
            if (m.folder == folder)
                return m.map;
        return std::nullopt;
    }

    int Library::folderOfFile (const juce::File& file) const
    {
        auto best = -1;
        for (int i = 0; i < (int) folders.size(); ++i)
        {
            const auto& f = folders[(size_t) i].folder;
            if ((file == f || file.isAChildOf (f))
                && (best < 0 || f.isAChildOf (folders[(size_t) best].folder)))
                best = i;
        }
        return best;
    }

    Library::MapChoice Library::mapChoiceFor (const juce::File& file) const
    {
        // The deepest folder with a choice: a FolderMap, else the linked folder's.
        MapChoice choice;
        const auto linked = folderOfFile (file);
        if (linked >= 0)
            choice = { folders[(size_t) linked].mapChoice(), folders[(size_t) linked].folder };
        for (const auto& m : folderMaps)
            if ((file == m.folder || file.isAChildOf (m.folder))
                && (choice.setOn == juce::File() || m.folder.isAChildOf (choice.setOn)))
                choice = { m.map, m.folder };
        return choice;
    }

    void Library::resolveMap (Groove& g, const synth::drums::notemap::Map& custom, int root) const
    {
        const auto choice = mapChoiceFor (g.file);
        juce::String why;
        Layout layout;
        if (choice.map == autoMap)
            layout = detectLayout (g, &why);
        else
        {
            layout = (Layout) choice.map;
            why = "set on \"" + choice.setOn.getFileName() + "\"";
        }
        useMap (g, synth::drums::notemap::mapFor (layout, custom, root));
        g.layout = layout;
        g.layoutKnown = true;
        g.mapWhy = why;
    }

    std::optional<Groove> Library::readGroove (const juce::File& file, const synth::drums::notemap::Map& custom, int root) const
    {
        auto g = grooves::read (file, synth::drums::notemap::grooveLibrary());
        if (g.has_value())
            resolveMap (*g, custom, root);
        return g;
    }

    void Library::setSubfolders (bool on)
    {
        if (on == subfolders)
            return;
        subfolders = on;
        save();
        sendChangeMessage();
    }

    synth::drums::notemap::Map Library::layoutFor (int folder, const synth::drums::notemap::Map& custom, int root) const
    {
        using namespace synth::drums::notemap;
        // (An AUTOMATIC folder: GROOVE LIBRARY here; its grooves each get their own through readGroove.)
        switch (folder >= 0 && folder < (int) folders.size() && ! folders[(size_t) folder].automatic ? folders[(size_t) folder].layout
                                                                                                      : Layout::grooveLibrary)
        {
            case Layout::root: return rootLayout (root);
            case Layout::generalMidi: return generalMidi();
            case Layout::custom: return custom;
            case Layout::grooveLibrary: break;
        }
        return grooveLibrary();
    }

    void Library::stopScan()
    {
        if (scanner != nullptr)
            scanner->signalStop();
        scanner.reset();   // waits for it to stop
        scanning = false;
    }

    bool Library::checkedThisSessionAlready() const
    {
        std::lock_guard<std::mutex> guard (sessionLock);
        const auto known = checkedThisSession.find (indexFile.getFullPathName());
        return known != checkedThisSession.end() && known->second == foldersChecked() + "#" + indexStamp (indexFile);
    }

    void Library::scan (bool onlyIfNeeded)
    {
        stopScan();
        const auto check = ! (onlyIfNeeded && checkedThisSessionAlready());
        if (! check && indexLoaded)
            return;   // listed, and checked this session (by this PR7-D or another)
        scanning = true;
        scanned = 0;
        looked = 0;
        scanner = std::make_unique<Scanner> (*this, check);
        scanner->startThread (juce::Thread::Priority::low);
    }

    void Library::scanNow()
    {
        stopScan();
        scanning = true;
        scanned = 0;
        looked = 0;
        read (nullptr, true);
        scanning = false;
        sendChangeMessage();
    }

    void Library::read (const std::atomic<bool>* stop, bool check)
    {
        // What was read before, by path: a file whose size, date and folder map haven't changed isn't read again.
        std::map<juce::String, std::pair<juce::String, Entry>> before;
        std::map<juce::String, juce::String> beforeNot;   // 0.70.1: files that weren't grooves, by their stamp
        if (const auto xml = juce::XmlDocument::parse (indexFile))
        {
            for (const auto* x : xml->getChildWithTagNameIterator ("G"))
                before[x->getStringAttribute ("path")] = { x->getStringAttribute ("stamp"), fromXml (*x) };
            for (const auto* x : xml->getChildWithTagNameIterator ("N"))
                beforeNot[x->getStringAttribute ("path")] = x->getStringAttribute ("stamp");
        }

        // 0.15.2: listed at once from what was read before (off the window's thread), then checked.
        if (! indexLoaded)
        {
            std::vector<Entry> known;
            for (const auto& [path, item] : before)
            {
                auto e = item.second;
                e.fromDatabase = item.first.startsWith ("db");
                if (const auto f = folderOfFile (e.file); f >= 0)   // (0.96.0: the deepest)
                {
                    e.folder = f;
                    e.name = e.file.getFileNameWithoutExtension();
                    e.family = e.file.getParentDirectory().getFileName();
                    e.part = partOf (e.file);
                    known.push_back (std::move (e));
                }
            }
            cacheEntries (known);
            publish (std::move (known));
            rememberNotGrooves (beforeNot);   // 0.70.1
            indexLoaded = true;
            sendChangeMessage();
        }
        if (! check || (stop != nullptr && stop->load()))
            return;

        std::vector<Entry> found;
        std::set<juce::String> seen;
        std::map<juce::String, juce::String> notSeen;   // 0.70.1: files met that aren't grooves (path, stamp)
        auto changed = false;   // anything read anew (else the index stays as it is)
        // 0.33.1: grooves read anew go into the list as the scan goes (every half second), not only when it ends: a
        // newly linked folder of thousands fills in as it's read instead of staying empty until the last file.
        std::vector<Entry> fresh;
        auto lastShown = juce::Time::getMillisecondCounterHiRes();
        const auto showFresh = [&]
        {
            if (fresh.empty())
                return;
            std::set<juce::String> paths;
            for (const auto& e : fresh)
                paths.insert (e.file.getFullPathName());
            std::vector<Entry> listed;
            {
                const auto now = getCatalogue();
                listed.reserve (now->entries.size() + fresh.size());
                for (size_t i = 0; i < now->entries.size(); ++i)
                    if (paths.count (now->paths[i]) == 0)
                        listed.push_back (now->entries[i]);
            }
            for (auto& e : fresh)
                listed.push_back (std::move (e));
            fresh.clear();
            cacheEntries (listed, true);
            publish (std::move (listed));
            indexLoaded = true;
            lastShown = juce::Time::getMillisecondCounterHiRes();
            sendChangeMessage();
        };
        juce::XmlElement index ("GrooveIndex");
        // 0.62.0: the index's entries gathered here and put in once at the end (`finishIndex`): juce::XmlElement's
        // addChildElement walks its whole list to the end each time, so 100,000 grooves cost about 5 billion steps (a
        // check with nothing changed took 5 minutes of a core).
        std::vector<std::unique_ptr<juce::XmlElement>> indexItems;
        const auto finishIndex = [&]
        {
            for (const auto& [path, key] : notSeen)
            {
                auto n = std::make_unique<juce::XmlElement> ("N");
                n->setAttribute ("path", path);
                n->setAttribute ("stamp", key);
                indexItems.push_back (std::move (n));
            }
            for (auto it = indexItems.rbegin(); it != indexItems.rend(); ++it)
                index.prependChildElement (it->release());   // (in front: no walk; reversed, so in the order read)
            indexItems.clear();
        };
        // 0.33.2: the folder the page is showing is walked first (then every linked folder, skipping what it read), so
        // the grooves you're looking at come in first however big the rest is.
        const auto walk = [&] (int f, const juce::File& from)
        {
            // Each groove read with its own map (0.96.0): its folder's choice, or AUTOMATIC's from the groove. CUSTOM
            // and ROOT: the factory layout and C1 here (the plugin's own map can change any time).
            const auto map = synth::drums::notemap::grooveLibrary();
            const auto resolved = [this] (std::optional<Groove> g)
            {
                if (g.has_value())
                    resolveMap (*g, synth::drums::notemap::grooveLibrary(), 36);
                return g;
            };
            const auto add = [&] (const juce::File& file, const juce::String& key, auto readIt, const db::Contents::Item* item = nullptr)
            {
                const auto path = file.getFullPathName();
                if (seen.count (path) > 0 || notSeen.count (path) > 0)
                    return;   // (walked already: the folder shown first)
                // 0.70.1: a file found before not to be a groove, unchanged: not read again.
                if (const auto bad = beforeNot.find (path); bad != beforeNot.end() && bad->second == key)
                {
                    notSeen[path] = key;
                    return;
                }
                Entry e;
                auto isNew = false;
                if (const auto known = before.find (path); known != before.end() && known->second.first == key)
                    e = known->second.second;
                else if (const auto g = resolved (readIt()))
                {
                    e = entryOf (*g, f, g->map);
                    if (item != nullptr)
                    {
                        e.tags = item->tags;
                        e.priority = item->priority;
                    }
                    changed = true;
                    ++scanned;
                    isNew = true;
                }
                else
                {
                    // Not a groove (no notes, or not a MIDI file): remembered, so it's neither read again nor taken
                    // for a new file (0.70.1).
                    notSeen[path] = key;
                    changed = true;
                    return;
                }
                seen.insert (file.getFullPathName());
                e.fromDatabase = key.startsWith ("db");
                e.folder = f;
                if (const auto deepest = folderOfFile (file); deepest >= 0)
                    e.folder = deepest;   // (0.96.0: the deepest linked folder it's in, when linked folders nest)
                e.name = file.getFileNameWithoutExtension();
                e.family = file.getParentDirectory().getFileName();
                e.part = partOf (file);
                indexItems.push_back (toXml (e, key));
                if (isNew)
                {
                    fresh.push_back (e);
                    if (juce::Time::getMillisecondCounterHiRes() - lastShown >= showFreshEveryMs.load())
                        showFresh();
                }
                found.push_back (std::move (e));
            };
            for (const auto& item : juce::RangedDirectoryIterator (from, true, juce::String ("*.mid;*.midi;") + db::wildcard, juce::File::findFiles))
            {
                if ((stop != nullptr && stop->load()) || (int) found.size() >= maxFiles)
                    break;
                ++looked;
                const auto file = item.getFile();
                if (isMacCompanion (file))
                    continue;   // 0.70.1
                if (! file.hasFileExtension ("mid;midi"))
                {
                    // A groove database (0.15.0): each groove in it, as if a file inside it; known ones by the database's
                    // own size and date.
                    if (! db::isDatabase (file))
                        continue;
                    const auto key = "db4:" + stamp (file, mapChoiceFor (file).map);   // (4: with the database's labels, 0.16.0)
                    // 0.15.2: unchanged (its size and date as read before): its grooves as listed, without reading it.
                    const auto inside = file.getFullPathName() + juce::File::getSeparatorString();
                    std::vector<juce::File> listed;
                    for (auto it = before.lower_bound (inside); it != before.end() && it->first.startsWith (inside); ++it)
                        if (it->second.first == key)
                            listed.push_back (juce::File (it->first));
                    if (! listed.empty())
                    {
                        for (const auto& groove : listed)
                            add (groove, key, [] { return std::optional<Groove>(); });
                        continue;
                    }
                    const auto contents = db::load (file);
                    for (const auto& groove : contents->items)
                    {
                        if ((stop != nullptr && stop->load()) || (int) found.size() >= maxFiles)
                            break;
                        add (groove.file, key, [&]
                        {
                            juce::MemoryInputStream in (groove.midi, false);
                            return grooves::read (in, groove.file, map);
                        }, &groove);
                    }
                    continue;
                }
                add (file, stamp (file, mapChoiceFor (file).map), [&] { return grooves::read (file, map); });
            }
        };
        const auto first = getFocus();
        if (first.isDirectory())
            for (int f = 0; f < (int) folders.size(); ++f)
                if (first == folders[(size_t) f].folder || first.isAChildOf (folders[(size_t) f].folder))
                {
                    walk (f, first);
                    showFresh();
                    break;
                }
        for (int f = 0; f < (int) folders.size(); ++f)
            walk (f, folders[(size_t) f].folder);
        indexFile.getParentDirectory().createDirectory();
        if (stop != nullptr && stop->load())
        {
            // Stopped (another scan, or this PR7-D removed): what it read anew is kept, with the rest as before, so the
            // next one carries on from here.
            showFresh();
            if (changed)
            {
                for (const auto& [path, item] : before)
                    if (seen.count (path) == 0)
                        indexItems.push_back (toXml (item.second, item.first));
                for (const auto& [path, key] : beforeNot)
                    notSeen.emplace (path, key);   // (not come to yet: kept)
                finishIndex();
                index.writeTo (indexFile);
            }
            rememberNotGrooves (notSeen);
            return;
        }
        rememberNotGrooves (notSeen);
        cacheEntries (found);
        publish (std::move (found));
        indexLoaded = true;   // what's listed is newer than the index
        // Written only when something changed (a file read anew, or one gone): 10,000 grooves are megabytes.
        if (changed || seen.size() != before.size() || notSeen.size() != beforeNot.size() || ! indexFile.existsAsFile())
        {
            finishIndex();
            index.writeTo (indexFile);
        }
        lastChecked = juce::Time::getCurrentTime();
        std::lock_guard<std::mutex> guard (sessionLock);
        checkedThisSession[indexFile.getFullPathName()] = foldersChecked() + "#" + indexStamp (indexFile);
    }

    void Library::rememberNotGrooves (const std::map<juce::String, juce::String>& paths)
    {
        std::lock_guard<std::mutex> guard (focusLock);
        for (const auto& [path, key] : paths)
            notGrooves.insert (path);
    }

    void Library::setFocus (const juce::File& folder)
    {
        std::lock_guard<std::mutex> guard (focusLock);
        focus = folder;
    }

    juce::File Library::getFocus() const
    {
        std::lock_guard<std::mutex> guard (focusLock);
        return focus;
    }

    bool Library::hasUnlisted (const juce::File& folder, int upTo) const
    {
        // MIDI files in `folder` (and its subfolders, the first `upTo`) the list doesn't have: new since the last check.
        if (! folder.isDirectory())
            return false;
        std::set<juce::String> notGroovesNow;
        {
            std::lock_guard<std::mutex> guard (focusLock);
            notGroovesNow = notGrooves;
        }
        std::set<juce::String> listed;
        {
            const auto now = getCatalogue();
            if ((int) now->entries.size() >= maxFiles)
                return false;   // (the library is full: nothing more would be listed)
            const auto folderKey = pathKey (folder.getFullPathName());   // (0.86.0: on bytes)
            for (size_t i = 0; i < now->paths.size(); ++i)
                if (keyIsIn (now->pathKeys[i], folderKey))
                    listed.insert (now->paths[i]);
        }
        auto count = 0;
        for (const auto& item : juce::RangedDirectoryIterator (folder, true, "*.mid;*.midi", juce::File::findFiles))
        {
            const auto path = item.getFile().getFullPathName();
            if (! isMacCompanion (item.getFile()) && listed.count (path) == 0 && notGroovesNow.count (path) == 0)
                return true;
            if (++count >= upTo)
                break;
        }
        return false;
    }

    std::vector<Entry> Library::getEntries() const
    {
        return getCatalogue()->entries;
    }

    std::shared_ptr<const Catalogue> Library::getCatalogue() const
    {
        std::lock_guard<std::mutex> guard (lock);
        return catalogue;
    }

    void Library::publish (std::vector<Entry>&& list)
    {
        auto made = makeCatalogue (std::move (list));
        // 0.86.0: its order for the page's sort worked out here (the scanner's thread), not on the next click.
        Order last;
        {
            std::lock_guard<std::mutex> guard (lock);
            last.sortOrder = order.sortOrder;
            last.lastSongBpm = order.lastSongBpm;
            last.lastSongNumerator = order.lastSongNumerator;
            last.lastSongDenominator = order.lastSongDenominator;
        }
        auto ordered = makeOrder (made, last.sortOrder, last.lastSongBpm, last.lastSongNumerator, last.lastSongDenominator);
        {
            std::lock_guard<std::mutex> guard (lock);
            std::swap (catalogue, made);
            order = std::move (ordered);
            ++generation;
            matchScores.clear();
        }
        letGo (std::move (made));   // (the old one)
    }

    void letGo (std::shared_ptr<const Catalogue>&& old)
    {
        if (old == nullptr)
            return;
        if (old.use_count() > 1 || old->entries.size() < 2000)
        {
            old.reset();   // (someone else still has it, or it's small)
            return;
        }
        juce::Thread::launch ([last = std::move (old)]() mutable { last.reset(); });
    }

    int Library::getNumEntries() const
    {
        return (int) getCatalogue()->entries.size();
    }

    bool pathIsIn (const juce::String& path, const juce::String& folder)
    {
        // (As juce::File compares paths: without case on Windows.)
       #if JUCE_WINDOWS
        if (folder.isEmpty() || ! path.startsWithIgnoreCase (folder))
       #else
        if (folder.isEmpty() || ! path.startsWith (folder))
       #endif
            return false;
        if (path.length() == folder.length())
            return true;
        const auto next = path[folder.length()];
        return next == '/' || next == '\\' || folder.endsWithChar ('/') || folder.endsWithChar ('\\');
    }

    bool pathIsDirectlyIn (const juce::String& path, const juce::String& folder)
    {
        if (! pathIsIn (path, folder) || path.length() == folder.length())
            return false;
        const auto rest = path.substring (folder.length() + (folder.endsWithChar ('/') || folder.endsWithChar ('\\') ? 0 : 1));
        return ! rest.containsAnyOf ("/\\");
    }

    std::string pathKey (const juce::String& path)
    {
       #if JUCE_WINDOWS
        return path.toLowerCase().toStdString();
       #else
        return path.toStdString();
       #endif
    }

    bool keyIsIn (const std::string& path, const std::string& folder) noexcept
    {
        // As pathIsIn, on bytes.
        if (folder.empty() || path.size() < folder.size() || path.compare (0, folder.size(), folder) != 0)
            return false;
        if (path.size() == folder.size())
            return true;
        const auto next = path[folder.size()];
        const auto last = folder.back();
        return next == '/' || next == '\\' || last == '/' || last == '\\';
    }

    bool keyIsDirectlyIn (const std::string& path, const std::string& folder) noexcept
    {
        if (! keyIsIn (path, folder) || path.size() == folder.size())
            return false;
        const auto last = folder.back();
        const auto from = folder.size() + (last == '/' || last == '\\' ? 0 : 1);
        return path.find_first_of ("/\\", from) == std::string::npos;
    }

    FilterIds::FilterIds (const Catalogue& all, const Filters& filters)
    {
        active = ! filters.isEmpty();
        for (int c = 0; c < numColumns; ++c)
        {
            const auto& known = all.values[(size_t) c];
            for (const auto& v : filters.include[(size_t) c])
            {
                const auto at = known.indexOf (v);
                if (at >= 0)
                    include[(size_t) c].push_back (at);
                else if (c == (int) Column::type)
                    impossible[(size_t) c] = true;   // (every TYPE chosen must be there: one no groove has passes none)
            }
            for (const auto& v : filters.exclude[(size_t) c])
                if (const auto at = known.indexOf (v); at >= 0)
                    exclude[(size_t) c].push_back (at);
            // An include of only values the library hasn't (any-of columns): none passes either.
            if (c != (int) Column::type && include[(size_t) c].empty() && ! filters.include[(size_t) c].isEmpty())
                impossible[(size_t) c] = true;
        }
    }

    bool FilterIds::passes (const Catalogue& all, size_t entry) const
    {
        // As Filters::passes, by the catalogue's numbers.
        if (! active)
            return true;
        for (int c = 0; c < numColumns; ++c)
        {
            if (impossible[(size_t) c])
                return false;
            const auto& in = include[(size_t) c];
            const auto& out = exclude[(size_t) c];
            if (in.empty() && out.empty())
                continue;
            const auto& f = all.first[(size_t) c];
            const auto* idsFrom = all.ids[(size_t) c].data() + f[entry];
            const auto* idsTo = all.ids[(size_t) c].data() + f[entry + 1];
            const auto has = [idsFrom, idsTo] (int id) { return std::find (idsFrom, idsTo, id) != idsTo; };
            if (c == (int) Column::type)
            {
                if (! std::all_of (in.begin(), in.end(), has))
                    return false;
            }
            else if (! in.empty() && ! std::any_of (in.begin(), in.end(), has))
                return false;
            if (std::any_of (out.begin(), out.end(), has))
                return false;
        }
        return true;
    }

    std::shared_ptr<const Catalogue> makeCatalogue (std::vector<Entry>&& list)
    {
        auto made = std::make_shared<Catalogue>();
        made->entries = std::move (list);
        const auto n = made->entries.size();
        made->paths.reserve (n);
        made->pathKeys.reserve (n);
        made->searchText.reserve (n);
        for (const auto& e : made->entries)
        {
            made->paths.push_back (e.file.getFullPathName());
            made->pathKeys.push_back (pathKey (made->paths.back()));
            made->searchText.push_back ((e.cached != nullptr ? e.cached->haystack
                : (e.name + " " + e.family + " " + e.file.getParentDirectory().getParentDirectory().getFileName()).toLowerCase())
                                            .toStdString());
        }

        // The filter columns' values, and each groove's as numbers.
        juce::StringArray scratch;
        for (int c = 0; c < numColumns; ++c)
        {
            std::set<juce::String> seen;
            for (const auto& e : made->entries)
                for (const auto& v : valuesIn (e, (Column) c, scratch))
                    seen.insert (v);
            juce::StringArray all;
            for (const auto& v : seen)
                all.add (v);
            all = sortedValues ((Column) c, all);
            std::map<juce::String, int> idOf;
            for (int k = 0; k < all.size(); ++k)
                idOf[all[k]] = k;
            auto& first = made->first[(size_t) c];
            auto& ids = made->ids[(size_t) c];
            first.reserve (n + 1);
            ids.reserve (n);
            for (const auto& e : made->entries)
            {
                first.push_back ((int) ids.size());
                for (const auto& v : valuesIn (e, (Column) c, scratch))
                    ids.push_back (idOf[v]);
            }
            first.push_back ((int) ids.size());
            made->values[(size_t) c] = std::move (all);
        }

        // The folders inside groove databases, from the grooves' paths: each folder up to the database under its
        // parent; the database's own top folders under the folder the database is in too.
        std::map<juce::String, std::set<juce::String>> kids;
        std::set<juce::String> done, packs;
        const auto isDatabaseName = [] (const juce::String& name)
        {
            const auto lower = name.toLowerCase();
            return lower == "mididb" || lower.endsWith (".mididb");
        };
        for (const auto& e : made->entries)
        {
            if (! e.fromDatabase)
                continue;
            auto folder = e.file.getParentDirectory();
            while (folder.getParentDirectory() != folder && done.insert (folder.getFullPathName()).second)
            {
                const auto parent = folder.getParentDirectory();
                kids[parent.getFullPathName()].insert (folder.getFullPathName());
                if (isDatabaseName (parent.getFileName()))
                {
                    kids[parent.getParentDirectory().getFullPathName()].insert (folder.getFullPathName());
                    packs.insert (folder.getFullPathName());
                    break;
                }
                folder = parent;
            }
        }
        for (const auto& [parent, children] : kids)
        {
            auto& list = made->databaseFolders[parent];
            for (const auto& k : children)
                list.push_back (juce::File (k));
        }
        for (const auto& p : packs)
            made->packs.push_back (juce::File (p));
        std::sort (made->packs.begin(), made->packs.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; });
        return made;
    }

    juce::StringArray Entry::tagged (const juce::String& group) const
    {
        juce::StringArray values;
        const auto prefix = group + ":";
        for (const auto& t : tags)
            if (t.startsWith (prefix))
                values.add (t.substring (prefix.length()));
        return values;
    }

    juce::StringArray valuesOf (const Entry& e, Column c)
    {
        switch (c)
        {
            case Column::genre: return e.tagged ("Genre");
            case Column::playStyle: return e.tagged ("Play Style");
            case Column::type:
            {
                if (auto labelled = e.tagged ("Type"); ! labelled.isEmpty())
                    return labelled;
                // A MIDI file's, ours: how it's felt, and what it is.
                const auto kind = e.part == Part::fill ? "Fill" : e.part == Part::ending ? "Ending" : "Beat";
                return { e.feel == Feel::swung ? "Swing" : "Straight", kind };
            }
            case Column::time: return { e.signature() };
            case Column::hand:
            {
                if (auto labelled = e.tagged ("Power Hand"); ! labelled.isEmpty())
                    return labelled;
                return e.hand == PowerHand::none ? juce::StringArray() : juce::StringArray { powerHandNames[(int) e.hand] };
            }
            case Column::tempo:
            {
                if (! e.bpmKnown)
                    return { "Unknown" };
                const auto bpm = juce::roundToInt (e.bpm);
                if (bpm < 80) return { "Below 80" };
                if (bpm >= 160) return { "160 and up" };
                const auto low = bpm / 20 * 20;
                return { juce::String (low) + "-" + juce::String (low + 19) };
            }
            case Column::section: return { partNames[(int) e.part] };
        }
        return {};
    }

    const juce::StringArray& valuesIn (const Entry& e, Column c, juce::StringArray& scratch)
    {
        if (e.cached != nullptr)
            return e.cached->values[(size_t) c];
        scratch = valuesOf (e, c);
        return scratch;
    }

    void cacheEntries (std::vector<Entry>& list, bool keepValues)
    {
        // Each groove's column values and search text, and its place by name, worked out once (in the scanner's
        // thread when it's the one listing them).
        std::vector<size_t> order (list.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::sort (order.begin(), order.end(), [&list] (size_t a, size_t b)
        {
            if (const auto c = list[a].family.compareNatural (list[b].family); c != 0)
                return c < 0;
            return list[a].name.compareNatural (list[b].name) < 0;
        });
        std::vector<int> rank (list.size());
        for (size_t k = 0; k < order.size(); ++k)
            rank[order[k]] = (int) k;
        for (size_t i = 0; i < list.size(); ++i)
        {
            auto& e = list[i];
            e.nameRank = rank[i];
            if (keepValues && e.cached != nullptr)
                continue;   // (0.33.1) worked out before
            e.cached = nullptr;
            auto c = std::make_shared<Entry::Cached>();
            for (int col = 0; col < numColumns; ++col)
                c->values[(size_t) col] = valuesOf (e, (Column) col);
            c->haystack = (e.name + " " + e.family + " " + e.file.getParentDirectory().getParentDirectory().getFileName()).toLowerCase();
            e.cached = std::move (c);
        }
    }

    juce::String valueOf (const Entry& e, Column c)
    {
        if (e.cached != nullptr)
            return e.cached->values[(size_t) c].joinIntoString (", ");
        return valuesOf (e, c).joinIntoString (", ");
    }

    juce::StringArray orderOf (Column c)
    {
        switch (c)
        {
            case Column::type:
                return { "Straight", "Swing", "Beat", "Fill", "Ending", "Normal Time", "Half Time", "Double Time",
                         "Soft Hits", "Medium Hits", "Hard Hits" };
            case Column::playStyle: return { "Standard" };
            case Column::hand: return { "Hi-Hat Closed", "Hi-Hat Open", "Hi-Hat Pedal", "Ride", "Ride Crash", "Crash", "China", "Splash", "Percussion" };
            case Column::tempo: return { "Below 80", "80-99", "100-119", "120-139", "140-159", "160 and up", "Unknown" };
            case Column::section: return partNames;
            case Column::genre:
            case Column::time: break;
        }
        return {};
    }

    juce::StringArray sortedValues (Column c, juce::StringArray values)
    {
        const auto order = orderOf (c);
        std::sort (values.begin(), values.end(), [&] (const juce::String& a, const juce::String& b)
        {
            if (c == Column::time)
            {
                const auto da = a.fromFirstOccurrenceOf ("/", false, false).getIntValue(), db = b.fromFirstOccurrenceOf ("/", false, false).getIntValue();
                return da != db ? da < db : a.getIntValue() < b.getIntValue();
            }
            const auto ia = order.indexOf (a), ib = order.indexOf (b);
            if (ia != ib)
                return ia < 0 ? false : ib < 0 ? true : ia < ib;
            return a.compareNatural (b) < 0;
        });
        return values;
    }

    std::vector<Entry> Library::query (const juce::File& within, const juce::String& text, bool favouritesOnly, SortOrder sort,
                                       double songBpm, int songNumerator, int songDenominator, const Filters& filters,
                                       const SimilarSearch* similar) const
    {
        const auto found = find (within, text, favouritesOnly, sort, songBpm, songNumerator, songDenominator, filters, similar);
        std::vector<Entry> result;
        result.reserve (found.rows.size());
        for (size_t k = 0; k < found.rows.size(); ++k)
        {
            result.push_back (found.catalogue->entries[(size_t) found.rows[k]]);
            if (! found.match.empty())
                result.back().match = found.match[k];
        }
        return result;
    }

    bool Library::Order::fits (const std::shared_ptr<const Catalogue>& c, SortOrder sort, double bpm, int numerator,
                               int denominator) const
    {
        return catalogue.lock() == c && sortOrder == sort
            && songBpm == (sort.songTempo ? bpm : 0.0)
            && songNumerator == (sort.songSignature ? numerator : 0)
            && songDenominator == (sort.songSignature ? denominator : 0);
    }

    Library::Order Library::makeOrder (const std::shared_ptr<const Catalogue>& c, SortOrder sort, double songBpm,
                                       int songNumerator, int songDenominator)
    {
        Order made;
        made.catalogue = c;
        made.sortOrder = sort;
        made.songBpm = sort.songTempo ? songBpm : 0.0;
        made.songNumerator = sort.songSignature ? songNumerator : 0;
        made.songDenominator = sort.songSignature ? songDenominator : 0;
        made.lastSongBpm = songBpm;
        made.lastSongNumerator = songNumerator;
        made.lastSongDenominator = songDenominator;
        if (c == nullptr)
            return made;
        const auto& all = *c;
        made.rows.resize (all.entries.size());
        for (size_t i = 0; i < made.rows.size(); ++i)
            made.rows[i] = (int) i;
        const auto byName = [] (const Entry& a, const Entry& b)
        {
            if (a.cached != nullptr && b.cached != nullptr)
                return a.nameRank < b.nameRank;
            if (const auto k = a.family.compareNatural (b.family); k != 0)
                return k < 0;
            return a.name.compareNatural (b.name) < 0;
        };
        std::sort (made.rows.begin(), made.rows.end(), [&] (int ra, int rb)
        {
            const auto& a = all.entries[(size_t) ra];
            const auto& b = all.entries[(size_t) rb];
            if (sort.songSignature)
            {
                const auto ma = a.numerator == songNumerator && a.denominator == songDenominator;
                const auto mb = b.numerator == songNumerator && b.denominator == songDenominator;
                if (ma != mb)
                    return ma;
            }
            if (sort.songTempo)
            {
                const auto da = std::abs (a.bpm - songBpm), db = std::abs (b.bpm - songBpm);
                if (std::abs (da - db) > 1.0e-6)
                    return da < db;
            }
            if (sort.priority)
            {
                if (a.priority != b.priority)
                    return a.priority < b.priority;
                if (std::abs (a.intensity - b.intensity) > 1.0e-6f)
                    return a.intensity < b.intensity;   // the gentler groove first (our own measure)
            }
            if (byName (a, b))
                return true;
            if (byName (b, a))
                return false;
            return ra < rb;   // (ties in a fixed order: the same rows always list alike)
        });
        return made;
    }

    Library::Found Library::find (const juce::File& within, const juce::String& text, bool favouritesOnly, SortOrder sort,
                                  double songBpm, int songNumerator, int songDenominator, const Filters& filters,
                                  const SimilarSearch* similar) const
    {
        juce::StringArray wordList;
        wordList.addTokens (text.toLowerCase(), " ", "\"");
        wordList.removeEmptyStrings();
        std::vector<std::string> words;
        for (const auto& w : wordList)
            words.push_back (w.toStdString());
        Found out;
        out.catalogue = getCatalogue();
        const auto& all = *out.catalogue;
        // 0.86.0: the checks on bytes (Catalogue::pathKeys / searchText), the rows taken in the catalogue's kept order.
        const auto withinKey = within == juce::File() ? std::string() : pathKey (within.getFullPathName());
        // Folders left out of searches (0.16.0): only when browsing inside them.
        std::vector<std::string> leftOut;
        for (const auto& f : folders)
            if (f.excluded && ! (within == f.folder || within.isAChildOf (f.folder)))
                leftOut.push_back (pathKey (f.folder.getFullPathName()));
        std::set<juce::String> favouriteSet;
        if (favouritesOnly)
            for (const auto& f : favourites)
                favouriteSet.insert (f);
        const FilterIds filterIds (all, filters);
        const auto passes = [&] (size_t i)
        {
            const auto& key = all.pathKeys[i];
            if (! withinKey.empty() && ! (subfolders ? keyIsIn (key, withinKey) : keyIsDirectlyIn (key, withinKey)))
                return false;
            if (favouritesOnly && favouriteSet.count (all.paths[i]) == 0)
                return false;
            if (! leftOut.empty() && std::any_of (leftOut.begin(), leftOut.end(), [&key] (const std::string& f) { return keyIsIn (key, f); }))
                return false;
            if (! words.empty())
            {
                const auto& haystack = all.searchText[i];
                if (! std::all_of (words.begin(), words.end(), [&haystack] (const std::string& w) { return haystack.find (w) != std::string::npos; }))
                    return false;
            }
            return ! filterIds.active || filterIds.passes (all, i);
        };
        const auto byName = [] (const Entry& a, const Entry& b)
        {
            if (a.cached != nullptr && b.cached != nullptr)
                return a.nameRank < b.nameRank;
            if (const auto c = a.family.compareNatural (b.family); c != 0)
                return c < 0;
            return a.name.compareNatural (b.name) < 0;
        };
        if (similar != nullptr)
        {
            for (size_t i = 0; i < all.entries.size(); ++i)
                if (passes (i))
                    out.rows.push_back ((int) i);
            // Each groove's match, kept for the same search (filters and folders clicked during one ask again).
            std::vector<float> score (all.entries.size(), 0.0f);
            {
                std::lock_guard<std::mutex> guard (lock);
                const auto key = similar->rhythm.encode() + "#" + juce::String (similar->info.bpmKnown ? similar->info.bpm : -1.0, 3)
                               + "#" + juce::String (similar->info.feelKnown ? (int) similar->info.feel : -1);
                if (key != matchKey)
                {
                    matchKey = key;
                    matchScores.clear();
                }
                // 0.98.0: the grooves not scored yet, across the computer's cores (100,000 at ~30 us each).
                std::vector<int> toScore;
                for (const auto r : out.rows)
                {
                    if (const auto known = matchScores.find (all.paths[(size_t) r]); known != matchScores.end())
                        score[(size_t) r] = known->second;
                    else
                        toScore.push_back (r);
                }
                const auto scoreOf = [&] (int r)
                {
                    const auto& e = all.entries[(size_t) r];
                    return e.rhythm == nullptr ? 0.0f
                                               : (float) matchBeat (similar->rhythm, *e.rhythm, similar->info,
                                                                    BeatInfo { e.bpm, e.bpmKnown, e.feel, true });
                };
                const auto threads = toScore.size() < 2000 ? 1u : juce::jlimit (1u, 16u, std::thread::hardware_concurrency());
                if (threads <= 1)
                {
                    for (const auto r : toScore)
                        score[(size_t) r] = scoreOf (r);
                }
                else
                {
                    std::vector<std::thread> workers;
                    for (unsigned k = 0; k < threads; ++k)
                        workers.emplace_back ([&, k]
                        {
                            for (auto i = (size_t) k; i < toScore.size(); i += threads)
                                score[(size_t) toScore[i]] = scoreOf (toScore[i]);
                        });
                    for (auto& t : workers)
                        t.join();
                }
                for (const auto r : toScore)
                    matchScores[all.paths[(size_t) r]] = score[(size_t) r];
            }
            std::stable_sort (out.rows.begin(), out.rows.end(), [&] (int ra, int rb)
            {
                const auto ma = score[(size_t) ra], mb = score[(size_t) rb];
                return ma != mb ? ma > mb : byName (all.entries[(size_t) ra], all.entries[(size_t) rb]);
            });
            out.match.reserve (out.rows.size());
            for (const auto r : out.rows)
                out.match.push_back (score[(size_t) r]);
            return out;
        }

        // The whole catalogue in order, worked out once for this catalogue and sort (the song's tempo and signature
        // only count while their sorts are on; publish works it out ahead, in the scanner's thread).
        std::vector<int> ordered;
        {
            std::lock_guard<std::mutex> guard (lock);
            if (! order.fits (out.catalogue, sort, songBpm, songNumerator, songDenominator))
                order = makeOrder (out.catalogue, sort, songBpm, songNumerator, songDenominator);
            ordered = order.rows;   // (copied while held: a quarter of a millisecond for 100,000)
        }
        out.rows.reserve (ordered.size());
        for (const auto r : ordered)
            if (passes ((size_t) r))
                out.rows.push_back (r);
        return out;
    }

    bool Library::isFavourite (const juce::File& f) const
    {
        return favourites.contains (f.getFullPathName());
    }

    void Library::setFavourite (const juce::File& f, bool on)
    {
        if (on)
            favourites.addIfNotAlreadyThere (f.getFullPathName());
        else
            favourites.removeString (f.getFullPathName());
        save();
        sendChangeMessage();
    }

    void Library::setPreview (const Preview& p)
    {
        preview = p;
        save();
    }
}
