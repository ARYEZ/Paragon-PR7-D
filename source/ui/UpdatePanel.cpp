#include "UpdatePanel.h"

#include "ui/Logo.h"
#include "ui/ParagonLookAndFeel.h"

using namespace paragon::updates;

namespace pr7dupdates
{
    UpdateSource source()
    {
        UpdateSource s;
        s.repository = "ARYEZ/Paragon-PR7-D";
        s.product = "Paragon PR7-D";
        s.currentVersion = JucePlugin_VersionString;
        s.windowsAsset = "-Windows-VST3.zip";   // ParagonPR7-D-v0.96.0-Windows-VST3.zip, as the release job names them
        s.linuxAsset = "-Linux-VST3.zip";
        s.macAsset = {};                         // (no macOS build since 0.46.0)
        s.downloadFolder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                               .getChildFile ("Paragon").getChildFile ("Paragon PR7-D").getChildFile ("Updates");
        return s;   // (the notes stop at "## Installing", the install text every release repeats: the default)
    }

    juce::File bundleOf (const juce::File& module)
    {
        for (auto folder = module.getParentDirectory(); folder != folder.getParentDirectory(); folder = folder.getParentDirectory())
            // (A name before ".vst3": Linux's VST3 folder is "~/.vst3" itself, never to be taken for the bundle.)
            if (const auto name = folder.getFileName(); name.endsWithIgnoreCase (".vst3") && name.length() > 5)
                return folder;
        return {};
    }

    juce::File loadedBundle()
    {
        return bundleOf (juce::File::getSpecialLocation (juce::File::currentExecutableFile));
    }

    juce::String hostName()
    {
        const auto name = juce::File::getSpecialLocation (juce::File::hostApplicationPath).getFileNameWithoutExtension().trim();
        return name.isEmpty() ? juce::String ("YOUR DAW") : name.toUpperCase();
    }

    namespace settings
    {
        namespace
        {
            std::optional<std::optional<juce::File>> testFile;   // set: the tests' file (or none)

            std::unique_ptr<juce::PropertiesFile> open()
            {
                juce::PropertiesFile::Options options;
                if (testFile.has_value())
                    return testFile->has_value() ? std::make_unique<juce::PropertiesFile> (**testFile, options) : nullptr;
                // PR7-D's own settings file, the one the finish is kept in (Finish.cpp).
                options.applicationName = "Paragon PR7-D";
                options.folderName = "Paragon";
                options.filenameSuffix = "settings";
                options.osxLibrarySubFolder = "Application Support";
                return std::make_unique<juce::PropertiesFile> (options);
            }
        }

        void useFileForTests (std::optional<juce::File> file) { testFile = std::move (file); }
        bool none() { return testFile.has_value() && ! testFile->has_value(); }

        juce::String get (const juce::String& key, const juce::String& otherwise)
        {
            const auto file = open();
            return file != nullptr ? file->getValue (key, otherwise) : otherwise;
        }

        void set (const juce::String& key, const juce::String& value)
        {
            // Opened, changed and saved at once (as Finish does), so neither overwrites the other's keys.
            if (const auto file = open())
            {
                file->setValue (key, value);
                file->saveIfNeeded();
            }
        }

        bool autoCheck() { return get ("updateCheckAuto", "1") != "0"; }
        void setAutoCheck (bool on) { set ("updateCheckAuto", on ? "1" : "0"); }
    }
}

//==============================================================================
namespace
{
    void styleKey (juce::TextButton& key, bool primary)
    {
        key.setColour (juce::TextButton::buttonColourId, primary ? ParagonColours::accentDim.withAlpha (0.6f) : juce::Colour (0xff151217));
        key.setColour (juce::TextButton::textColourOffId, primary ? ParagonColours::accent : ParagonColours::text);
        key.setWantsKeyboardFocus (false);
    }

    constexpr auto dayMs = 24.0 * 60.0 * 60.0 * 1000.0;
}

UpdatePanel::UpdatePanel()
{
    setSize (640, 440);
    setInterceptsMouseClicks (true, true);   // over the window: nothing under it is clicked meanwhile
    styleKey (updateKey, true);
    styleKey (downloadKey, false);
    styleKey (laterKey, false);
    styleKey (againKey, true);
    styleKey (folderKey, false);
    updateKey.setTooltip ("Download it, unpack it, and put it in place of this one when you close your DAW");
    downloadKey.setTooltip ("Download the zip into Documents/Paragon/Paragon PR7-D/Updates, to install it yourself");
    updateKey.onClick = [this] { download (true); };
    downloadKey.onClick = [this] { download (false); };
    laterKey.onClick = [this] { close(); };
    againKey.onClick = [this] { readyAnswer.reset(); setLit (false); checkNow(); };
    folderKey.onClick = [this]
    {
        if (shownFolder.isDirectory())
            shownFolder.startAsProcess();
    };
    for (auto* key : { &updateKey, &downloadKey, &laterKey, &againKey, &folderKey })
        addChildComponent (*key);

    notes.setMultiLine (true, true);
    notes.setReadOnly (true);
    notes.setScrollbarsShown (true);
    notes.setCaretVisible (false);
    notes.setFont (juce::FontOptions (13.5f));
    notes.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff050405));
    notes.setColour (juce::TextEditor::textColourId, ParagonColours::text);
    notes.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    notes.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    notes.setColour (juce::TextEditor::highlightColourId, ParagonColours::accentDim);
    addChildComponent (notes);
}

UpdatePanel::~UpdatePanel() = default;

void UpdatePanel::setLit (bool on)
{
    if (lit == on)
        return;
    lit = on;
    if (onLitChanged)
        onLitChanged();
}

void UpdatePanel::showIt()
{
    setVisible (true);
    toFront (false);
}

void UpdatePanel::setState (State newState, const juce::String& newTitle, const juce::String& newSubtitle)
{
    state = newState;
    title = newTitle;
    subtitle = newSubtitle;
    const auto ready = state == State::ready && readyAnswer.has_value() && readyAnswer->asset.has_value();
    updateKey.setVisible (ready);
    downloadKey.setVisible (ready);
    againKey.setVisible (state == State::upToDate || state == State::failed);
    folderKey.setVisible (state == State::downloaded || state == State::notWritable || state == State::notInstalled);
    laterKey.setVisible (true);
    laterKey.setButtonText (state == State::ready ? "LATER" : "CLOSE");
    notes.setVisible (state == State::ready || state == State::downloaded || state == State::notWritable || state == State::notInstalled);
    if (! notes.isVisible())
        notes.clear();
    resized();
    repaint();
}

void UpdatePanel::checkNow()
{
    if (lit && readyAnswer.has_value())   // (the quiet check found it: no need to ask again)
    {
        showAnswer (*readyAnswer, false);
        return;
    }
    setState (State::checking, "CHECKING FOR UPDATES...", "ASKING GITHUB FOR PR7-D'S RELEASES.");
    showIt();
    if (isChecking())
    {
        showWhenChecked = true;   // (the quiet check is already asking: its answer will show)
        return;
    }
    checkJob = std::make_unique<Job<Answer>> ([source = pr7dupdates::source()] (const std::atomic<bool>& cancelled)
                                              { return checkReleases (source, &cancelled); },
                                              [this] (Answer answer) { showAnswer (answer, false); });
}

bool UpdatePanel::checkIfDue()
{
    namespace settings = pr7dupdates::settings;
    if (settings::none() || ! settings::autoCheck() || isChecking())
        return false;
    const auto now = juce::Time::currentTimeMillis();
    const auto last = settings::get ("updateCheckLast").getLargeIntValue();
    if (last > 0 && (double) (now - last) < dayMs && now >= last)
        return false;
    settings::set ("updateCheckLast", juce::String (now));
    checkJob = std::make_unique<Job<Answer>> ([source = pr7dupdates::source()] (const std::atomic<bool>& cancelled)
                                              { return checkReleases (source, &cancelled); },
                                              [this] (Answer answer) { showAnswer (answer, true); });
    return true;
}

void UpdatePanel::showAnswer (const Answer& answer, bool quiet)
{
    const auto current = pr7dupdates::source().currentVersion;
    if (quiet && ! showWhenChecked)
    {
        // The quiet check: only the key, and only when there's one to have.
        if (answer.reached && answer.newer)
        {
            readyAnswer = answer;
            setLit (true);
        }
        return;
    }
    showWhenChecked = false;
    if (! answer.reached)
        setState (State::failed, "COULDN'T CHECK FOR UPDATES", answer.error.toUpperCase());
    else if (! answer.newer)
    {
        readyAnswer.reset();
        setLit (false);
        setState (State::upToDate, "UP TO DATE: " + current, "PR7-D " + current + " IS THE NEWEST RELEASE (" + answer.newest + ").");
    }
    else
    {
        readyAnswer = answer;
        setLit (true);
        setState (State::ready, answer.newest + " IS READY",
                  answer.asset.has_value()
                      ? "YOU HAVE " + current + ". UPDATE PUTS IT IN PLACE WHEN YOU CLOSE " + pr7dupdates::hostName() + "."
                      : answer.noAsset.toUpperCase());
        notes.setText (answer.notesText (pr7dupdates::source().notesEndAt), false);
        notes.moveCaretToTop (false);
    }
    showIt();
}

void UpdatePanel::download (bool thenInstall)
{
    if (! readyAnswer.has_value() || ! readyAnswer->asset.has_value())
        return;
    const auto asset = *readyAnswer->asset;
    const auto version = readyAnswer->newest;
    auto progress = std::make_shared<std::atomic<double>> (0.0);
    close();
    downloadJob = std::make_unique<Job<Downloaded>> (
        [asset, progress, source = pr7dupdates::source()] (const std::atomic<bool>& cancelled)
        {
            Downloaded d;
            d.file = downloadAsset (asset, source.downloadFolder, source, d.error, &cancelled,
                                    [progress] (double p) { progress->store (juce::jlimit (0.0, 1.0, p)); });
            progress->store (-1.0);   // (the progress box hides itself)
            return d;
        },
        [this, thenInstall, version] (Downloaded d)
        {
            if (d.file == juce::File())
            {
                setState (State::failed, "THE DOWNLOAD FAILED", d.error.toUpperCase());
                showIt();
            }
            else if (thenInstall)
                startInstall (d.file, version);
            else
            {
                shownFolder = d.file.getParentDirectory();
                setState (State::downloaded, version + " IS DOWNLOADED",
                          "UNZIP IT AND COPY " + juce::String (pr7dupdates::bundleName).toUpperCase()
                              + " INTO YOUR VST3 FOLDER, WITH YOUR DAW CLOSED.");
                notes.setText (d.file.getFullPathName(), false);
                showIt();
            }
        });
    if (showProgress)
        showProgress ({ "DOWNLOADING PR7-D " + version, [progress] { return progress->load(); },
                        [safe = juce::Component::SafePointer<UpdatePanel> (this)]
                        {
                            if (safe == nullptr || safe->downloadJob == nullptr)
                                return;
                            safe->downloadJob->cancel();   // (the half-downloaded file is deleted)
                            safe->setState (State::ready, safe->getReadyVersion() + " IS READY", "THE DOWNLOAD WAS CANCELLED.");
                            safe->notes.setText (safe->readyAnswer->notesText (pr7dupdates::source().notesEndAt), false);
                            safe->showIt();
                        } });
}

void UpdatePanel::startInstall (const juce::File& zip, const juce::String& version)
{
    setState (State::checking, "UNPACKING " + version + "...", "GETTING THE NEW PR7-D READY.");
    showIt();
    installJob = std::make_unique<Job<Installed>> (
        [zip, version, bundle = pr7dupdates::loadedBundle(), folder = pr7dupdates::source().downloadFolder] (const std::atomic<bool>&)
        { return install (zip, version, bundle, folder); },
        [this, version] (Installed result) { installed (result, version); });
}

UpdatePanel::Installed UpdatePanel::install (const juce::File& zip, const juce::String& version, const juce::File& bundle,
                                             const juce::File& folder, bool startIt)
{
    Installed result;
    result.unpacked = folder.getChildFile (version);
    if (! extractZip (zip, result.unpacked, result.error))
        return result;
    // The zip holds "Paragon PR7-D.vst3" (a folder) at its top; looked for deeper too.
    auto fresh = result.unpacked.getChildFile (pr7dupdates::bundleName);
    if (! fresh.isDirectory())
        for (const auto& entry : juce::RangedDirectoryIterator (result.unpacked, true, pr7dupdates::bundleName, juce::File::findDirectories))
        {
            fresh = entry.getFile();
            break;
        }
    if (! fresh.isDirectory())
    {
        result.error = "The zip has no " + juce::String (pr7dupdates::bundleName) + " in it";
        return result;
    }
    if (bundle == juce::File() || ! bundle.isDirectory())
    {
        result.error = "Couldn't find where this PR7-D is installed: copy " + juce::String (pr7dupdates::bundleName)
                       + " from the folder that opened into your VST3 folder";
        result.notWritable = true;
        return result;
    }
    // The bundle and the folder the module sits in must both take new files (Program Files without admin rights won't).
    auto writable = canWriteTo (bundle);
    for (const auto& entry : juce::RangedDirectoryIterator (bundle.getChildFile ("Contents"), false, "*", juce::File::findDirectories))
        writable = writable && canWriteTo (entry.getFile());
    if (! writable)
    {
        result.notWritable = true;
        return result;
    }

    HelperPlan plan;
    plan.copies.push_back ({ fresh, bundle });
    plan.waitForPid = currentProcessId();   // a plug-in's process is its DAW's: nothing is copied while it runs
    plan.waitSeconds = 7 * 24 * 60 * 60;    // (a DAW can stay open for days; then the helper gives up and says so)
    plan.log = folder.getChildFile ("update log.txt");
    if (! startIt)   // (tests: the script written, not run)
    {
        result.helper = folder.getChildFile (helperFileName());
        result.started = result.helper.replaceWithText (helperScript (plan), false, false, "\n");
        return result;
    }
    result.started = startHelper (plan, folder, result.error, &result.helper);
    return result;
}

void UpdatePanel::installed (const Installed& result, const juce::String& version)
{
    namespace settings = pr7dupdates::settings;
    const auto host = pr7dupdates::hostName();
    if (result.started)
    {
        settings::set ("updatePending", version);
        settings::set ("updatePendingPid", juce::String (currentProcessId()));
        setState (State::installPending, "THE UPDATE INSTALLS WHEN YOU CLOSE " + host,
                  version + " IS UNPACKED AND WAITING. CLOSE " + host + " AND OPEN IT AGAIN: PR7-D WILL BE " + version + ".");
    }
    else if (result.notWritable)
    {
        shownFolder = result.unpacked;
        const auto where = pr7dupdates::loadedBundle().getParentDirectory();
        setState (State::notWritable, "PR7-D'S FOLDER CAN'T BE WRITTEN",
                  result.error.isNotEmpty() ? result.error.toUpperCase()
                                            : "IT NEEDS ADMIN RIGHTS. CLOSE " + host + ", THEN COPY "
                                                  + juce::String (pr7dupdates::bundleName).toUpperCase()
                                                  + " FROM THE FOLDER THAT OPENED INTO YOUR VST3 FOLDER.");
        notes.setText ("The new version, unpacked:\n" + result.unpacked.getFullPathName()
                           + (where != juce::File() ? "\n\nCopy it over the one in:\n" + where.getFullPathName() : juce::String()),
                       false);
        if (result.unpacked.isDirectory())
            result.unpacked.startAsProcess();
    }
    else
        setState (State::failed, "THE UPDATE COULDN'T BE INSTALLED", result.error.toUpperCase());
    showIt();
}

void UpdatePanel::afterLoad()
{
    namespace settings = pr7dupdates::settings;
    if (settings::none())
        return;
    const auto current = pr7dupdates::source().currentVersion;
    const auto last = settings::get ("updateLastVersion");
    if (last != current)
        settings::set ("updateLastVersion", current);
    const auto pending = settings::get ("updatePending");
    const auto pendingPid = settings::get ("updatePendingPid").getIntValue();

    if (last.isNotEmpty() && compareVersions (current, last) > 0)
    {
        if (pending.isNotEmpty())
            settings::set ("updatePending", {});
        setState (State::installed, "UPDATED TO " + current, "PR7-D WAS " + last + " BEFORE. WHAT'S NEW IS ON PR7-D'S RELEASES PAGE ON GITHUB.");
        showIt();
        return;
    }
    // An update left for a DAW that has closed since (another process now), and the version didn't change: the copy failed.
    if (pending.isNotEmpty() && pendingPid != currentProcessId())
    {
        settings::set ("updatePending", {});
        if (compareVersions (current, pending) < 0)
        {
            shownFolder = pr7dupdates::source().downloadFolder;
            setState (State::notInstalled, "THE UPDATE TO " + pending + " DIDN'T INSTALL",
                      "PR7-D IS STILL " + current + ". WHY IS IN UPDATE LOG.TXT, IN THE UPDATES FOLDER.");
            notes.setText (shownFolder.getChildFile ("update log.txt").getFullPathName(), false);
            showIt();
        }
    }
}

void UpdatePanel::resized()
{
    auto area = getLocalBounds().reduced (24, 20);
    auto keys = area.removeFromBottom (30);
    for (auto* key : { &laterKey, &downloadKey, &updateKey, &againKey, &folderKey })
        if (key->isVisible())
        {
            key->setBounds (keys.removeFromRight (key == &downloadKey ? 150 : 120));
            keys.removeFromRight (10);
        }
    area.removeFromBottom (14);
    area.removeFromTop (34 + 10 + 40);   // the title, the line under it
    notes.setBounds (area);
}

void UpdatePanel::paint (juce::Graphics& g)
{
    // The progress box's look (PR7-S's question boxes): black pearl, a red glow along the edge.
    const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (juce::Colour (0xff0c0a0d));
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (ParagonColours::glow.withAlpha (0.35f));
    g.drawRoundedRectangle (bounds.reduced (1.5f), 7.0f, 3.0f);
    g.setColour (ParagonColours::glow);
    g.drawRoundedRectangle (bounds, 8.0f, 1.2f);

    auto area = bounds.reduced (24.0f, 20.0f);
    auto top = area.removeFromTop (34.0f);
    Logo::drawMark (g, top.removeFromLeft (34.0f).reduced (2.0f), juce::Justification::centredLeft,
                    { juce::Colours::white, ParagonColours::glow, {}, {}, 1.0f, true });
    top.removeFromLeft (12.0f);
    g.setColour (ParagonColours::text);
    g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    g.drawText (title, top, juce::Justification::centredLeft, true);
    area.removeFromTop (10.0f);
    g.setColour (ParagonColours::textDim);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawFittedText (subtitle, area.removeFromTop (40.0f).toNearestInt(), juce::Justification::topLeft, 3, 1.0f);
}
