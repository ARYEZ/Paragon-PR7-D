// CHECK FOR UPDATES (0.96.0): engine/Updates.h is PR7-S's (e2c3800, 0.299.1), copied unchanged; these are the parts
// of PR7-S's tests/UpdateTests.cpp that fit a plug-in (with PR7-D's zip names), then PR7-D's own: its source, finding
// the .vst3 bundle from a module's path, UPDATE's unpacking and helper, the panel and SETTINGS' key.
// `[.updates-live]` really asks GitHub (hidden: run it by hand).
#include <catch2/catch_test_macros.hpp>

#include "PluginProcessor.h"
#include "engine/Updates.h"
#include "ui/MainView.h"
#include "ui/UpdatePanel.h"

#include <thread>

using namespace paragon::updates;

namespace
{
    // Shaped like GitHub's answer (fields we don't read left out): newest first as GitHub gives them, a draft and a
    // prerelease that mustn't count, one release with no Linux zip yet. PR7-D's assets end "-<OS>-VST3.zip".
    const char* releasesJson = R"([
      { "tag_name": "v0.99.0", "name": "Paragon PR7-D v0.99.0", "draft": true, "prerelease": false,
        "body": "a draft", "html_url": "https://example.com/draft", "assets": [] },
      { "tag_name": "v0.98.0-beta", "name": "beta", "draft": false, "prerelease": true,
        "body": "a prerelease", "html_url": "https://example.com/beta", "assets": [] },
      { "tag_name": "v0.97.0", "name": "Paragon PR7-D v0.97.0", "draft": false, "prerelease": false,
        "html_url": "https://github.com/ARYEZ/Paragon-PR7-D/releases/tag/v0.97.0",
        "body": "\n**Bold news.** The `code` and [a link](https://example.com).\n\n* one\n* two\n\n\n## Installing\n\nDownload the zip.",
        "assets": [
          { "name": "ParagonPR7-D-v0.97.0-Linux-VST3.zip", "size": 9139773,
            "browser_download_url": "https://github.com/ARYEZ/Paragon-PR7-D/releases/download/v0.97.0/ParagonPR7-D-v0.97.0-Linux-VST3.zip" },
          { "name": "ParagonPR7-D-v0.97.0-Windows-VST3.zip", "size": 8371478,
            "browser_download_url": "https://github.com/ARYEZ/Paragon-PR7-D/releases/download/v0.97.0/ParagonPR7-D-v0.97.0-Windows-VST3.zip" } ] },
      { "tag_name": "v0.96.5", "name": "Paragon PR7-D v0.96.5", "draft": false, "prerelease": false,
        "body": "- **Seven** things.\n\n## Installing\nnot this", "html_url": "x",
        "assets": [ { "name": "ParagonPR7-D-v0.96.5-Windows-VST3.zip", "size": 10, "browser_download_url": "w" } ] },
      { "tag_name": "v0.96.0", "name": "Paragon PR7-D v0.96.0", "draft": false, "prerelease": false,
        "body": "ours", "html_url": "y", "assets": [] },
      { "tag_name": "v0.95.0", "name": "old", "draft": false, "prerelease": false, "body": "older", "html_url": "z", "assets": [] }
    ])";

    UpdateSource sourceAt (const juce::String& version)
    {
        auto s = pr7dupdates::source();
        s.currentVersion = version;
        return s;
    }

    std::vector<Release> releases()
    {
        juce::String error;
        return parseReleases (releasesJson, error);
    }

    // A zip shaped as PR7-D's release: "Paragon PR7-D.vst3" with its module and moduleinfo inside.
    juce::File makeReleaseZip (const juce::File& folder, const juce::String& moduleText)
    {
        const auto source = folder.getChildFile ("zip source");
        const auto module = source.getChildFile ("Paragon PR7-D.vst3/Contents/x86_64-win/Paragon PR7-D.vst3");
        module.getParentDirectory().createDirectory();
        module.replaceWithText (moduleText);
        source.getChildFile ("Paragon PR7-D.vst3/Contents/Resources/moduleinfo.json").create();
        juce::ZipFile::Builder builder;
        for (const auto& entry : juce::RangedDirectoryIterator (source, true, "*", juce::File::findFiles))
            builder.addFile (entry.getFile(), 6, entry.getFile().getRelativePathFrom (source).replaceCharacter ('\\', '/'));
        const auto zip = folder.getChildFile ("ParagonPR7-D-v0.97.0-Windows-VST3.zip");
        juce::FileOutputStream out (zip);
        builder.writeToStream (out, nullptr);
        return zip;
    }

    // The tests' own settings file while one lives (TestMain gives none at all otherwise).
    struct TestSettings
    {
        TestSettings() { pr7dupdates::settings::useFileForTests (file.getFile()); }
        ~TestSettings() { pr7dupdates::settings::useFileForTests (std::nullopt); }
        const juce::TemporaryFile file { ".settings" };
    };
}

TEST_CASE ("UPDATES 0.96.0: PR7-D's source, versions compared number by number", "[updates]")
{
    const auto source = pr7dupdates::source();
    CHECK (source.repository == "ARYEZ/Paragon-PR7-D");
    CHECK (source.currentVersion == JucePlugin_VersionString);
    CHECK (source.releasesUrl() == "https://api.github.com/repos/ARYEZ/Paragon-PR7-D/releases?per_page=30");
    CHECK (source.assetEndingFor (Platform::windows) == "-Windows-VST3.zip");
    CHECK (source.assetEndingFor (Platform::linux) == "-Linux-VST3.zip");
    CHECK (source.assetEndingFor (Platform::mac).isEmpty());
    CHECK (source.downloadFolder == juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                         .getChildFile ("Paragon/Paragon PR7-D/Updates"));

    CHECK (compareVersions ("0.96.0", "0.100.0") < 0);
    CHECK (compareVersions ("0.9.10", "0.9.9") > 0);   // (not as text)
    CHECK (compareVersions ("v0.96.0", "0.96.0") == 0);
    CHECK (compareVersions ("1.2", "1.2.0") == 0);
    CHECK (versionOfTag ("v0.96.0") == "0.96.0");
    CHECK (versionNumbers ("garbage").empty());
}

TEST_CASE ("UPDATES 0.96.0: GitHub's releases read, the answer, the notes since ours, PR7-D's zip", "[updates]")
{
    const auto all = releases();
    REQUIRE (all.size() == 4);   // (no draft, no prerelease)
    CHECK (all[0].version == "0.97.0");

    const auto ours = answerFrom (sourceAt ("0.96.0"), all, Platform::windows);
    CHECK (ours.reached);
    CHECK (ours.newer);
    CHECK (ours.newest == "0.97.0");
    REQUIRE (ours.since.size() == 2);   // 0.97.0 and 0.96.5
    REQUIRE (ours.asset.has_value());
    CHECK (ours.asset->name == "ParagonPR7-D-v0.97.0-Windows-VST3.zip");
    CHECK (answerFrom (sourceAt ("0.96.0"), all, Platform::linux).asset->name == "ParagonPR7-D-v0.97.0-Linux-VST3.zip");
    CHECK (! answerFrom (sourceAt ("0.96.0"), all, Platform::mac).asset.has_value());

    const auto notes = ours.notesText (pr7dupdates::source().notesEndAt);
    CHECK (notes.startsWith ("0.97.0\nBold news. The code and a link."));
    CHECK (notes.contains ("- one\n- two"));
    CHECK (notes.contains ("- Seven things."));
    CHECK (! notes.contains ("Download the zip"));
    CHECK (! notes.contains ("not this"));

    CHECK (! answerFrom (sourceAt ("0.97.0"), all, Platform::windows).newer);
    CHECK (! answerFrom (sourceAt ("0.98.0"), all, Platform::windows).newer);   // (ahead of the releases: a build here)

    juce::String limited;
    CHECK (parseReleases (R"({ "message": "API rate limit exceeded" })", limited).empty());
    CHECK (limited.contains ("rate limit"));
}

TEST_CASE ("UPDATES 0.96.0: the .vst3 bundle found from the module's path", "[updates]")
{
   #if JUCE_WINDOWS
    const juce::File vst3 ("C:\\Program Files\\Common Files\\VST3");
   #else
    const juce::File vst3 ("/home/me/.vst3");
   #endif
    const auto bundle = vst3.getChildFile ("Paragon PR7-D.vst3");
    // Windows: the module is a file of the bundle's name inside it; Linux: a .so.
    CHECK (pr7dupdates::bundleOf (bundle.getChildFile ("Contents/x86_64-win/Paragon PR7-D.vst3")) == bundle);
    CHECK (pr7dupdates::bundleOf (bundle.getChildFile ("Contents/x86_64-linux/Paragon PR7-D.so")) == bundle);
    // Upper case, and inside a folder of the user's own.
    CHECK (pr7dupdates::bundleOf (vst3.getChildFile ("Drums/PARAGON PR7-D.VST3/Contents/x86_64-win/m.vst3"))
           == vst3.getChildFile ("Drums/PARAGON PR7-D.VST3"));
    // Not in a bundle (this test program; an old single-file VST3): none.
    CHECK (pr7dupdates::bundleOf (vst3.getChildFile ("Paragon PR7-D.vst3x/m.dll")) == juce::File());
    CHECK (pr7dupdates::bundleOf (vst3.getChildFile ("Paragon PR7-D.dll")) == juce::File());
    CHECK (pr7dupdates::loadedBundle() == juce::File());   // (the tests aren't a plug-in)
    CHECK (pr7dupdates::hostName().isNotEmpty());
}

TEST_CASE ("UPDATES 0.96.0: UPDATE unpacks the zip and writes the helper: wait for the DAW, then copy the bundle", "[updates]")
{
    const juce::TemporaryFile temp;
    const auto folder = temp.getFile();
    REQUIRE (folder.createDirectory());
    const auto zip = makeReleaseZip (folder, "new module");
    const auto updates = folder.getChildFile ("Updates");
    const auto bundle = folder.getChildFile ("VST3/Paragon PR7-D.vst3");
    bundle.getChildFile ("Contents/x86_64-win").createDirectory();
    bundle.getChildFile ("Contents/x86_64-win/Paragon PR7-D.vst3").replaceWithText ("old module");

    const auto result = UpdatePanel::install (zip, "0.97.0", bundle, updates, false);
    INFO (result.error);
    CHECK (result.started);
    CHECK (! result.notWritable);
    CHECK (result.unpacked == updates.getChildFile ("0.97.0"));
    CHECK (result.unpacked.getChildFile ("Paragon PR7-D.vst3/Contents/x86_64-win/Paragon PR7-D.vst3").loadFileAsString() == "new module");
    const auto script = result.helper.loadFileAsString();
    // It waits for this process (a plug-in's is its DAW's), then copies the bundle's contents over the loaded one;
    // it starts nothing.
   #if ! JUCE_WINDOWS
    CHECK (script.contains ("while kill -0 " + juce::String (currentProcessId()) + " "));
    CHECK (script.contains ("cp -a '" + result.unpacked.getChildFile ("Paragon PR7-D.vst3").getFullPathName() + "'/. '"
                            + bundle.getFullPathName() + "'/"));
    CHECK (! script.contains ("nohup"));
   #else
    CHECK (script.contains ("tasklist /FI \"PID eq " + juce::String (currentProcessId()) + "\""));
    CHECK (script.contains ("robocopy"));
    CHECK (! script.contains ("start \"\""));
   #endif
    CHECK (script.contains ("604800"));   // (it waits up to a week for the DAW to close)
    CHECK (bundle.getChildFile ("Contents/x86_64-win/Paragon PR7-D.vst3").loadFileAsString() == "old module");   // (not yet)

    // Not knowing where PR7-D is (this test program, a single-file VST3): the hand-copy route, with the folder.
    const auto lost = UpdatePanel::install (zip, "0.97.0", {}, updates, false);
    CHECK (! lost.started);
    CHECK (lost.notWritable);
    CHECK (lost.error.contains ("Couldn't find where"));
    CHECK (lost.unpacked.getChildFile ("Paragon PR7-D.vst3").isDirectory());

    // A broken zip, and a zip without the bundle, say so.
    const auto broken = folder.getChildFile ("broken.zip");
    broken.replaceWithText ("not a zip");
    const auto bad = UpdatePanel::install (broken, "0.97.0", bundle, updates, false);
    CHECK (! bad.started);
    CHECK (bad.error.isNotEmpty());
}

#if ! JUCE_WINDOWS
TEST_CASE ("UPDATES 0.96.0: the Linux helper waits for the process, then copies the new bundle over the old", "[updates]")
{
    // PR7-S's helper test, with a bundle's shape and nothing started afterwards.
    const juce::TemporaryFile temp;
    const auto folder = temp.getFile();
    const auto from = folder.getChildFile ("new/Paragon PR7-D.vst3"), to = folder.getChildFile ("it's here/Paragon PR7-D.vst3");
    from.getChildFile ("Contents/x86_64-linux").createDirectory();
    from.getChildFile ("Contents/x86_64-linux/Paragon PR7-D.so").replaceWithText ("new");
    to.getChildFile ("Contents/x86_64-linux").createDirectory();
    to.getChildFile ("Contents/x86_64-linux/Paragon PR7-D.so").replaceWithText ("old");

    juce::ChildProcess sleeper;   // (a process the helper must wait for: it says its own id first, then sleeps)
    REQUIRE (sleeper.start (juce::StringArray { "/bin/sh", "-c", "echo $$; exec sleep 1" }));
    juce::String said;
    char buffer[1];
    for (int i = 0; i < 100 && ! said.containsChar ('\n'); ++i)
    {
        const auto got = sleeper.readProcessOutput (buffer, (int) sizeof (buffer));
        if (got > 0)
            said += juce::String::fromUTF8 (buffer, got);
        else
            juce::Thread::sleep (10);
    }
    const auto sleeperId = said.trim().getIntValue();
    REQUIRE (sleeperId > 0);
    HelperPlan plan;
    plan.copies.push_back ({ from, to });
    plan.waitForPid = sleeperId;
    plan.log = folder.getChildFile ("update log.txt");
    const auto script = folder.getChildFile ("update.sh");
    script.replaceWithText (helperScript (plan, Platform::linux), false, false, "\n");
    std::thread reaper ([&sleeper] { sleeper.waitForProcessToFinish (10000); });
    const auto started = juce::Time::getMillisecondCounterHiRes();
    juce::ChildProcess helper;
    REQUIRE (helper.start (juce::StringArray { "/bin/sh", script.getFullPathName() }));
    helper.waitForProcessToFinish (20000);
    reaper.join();
    INFO (plan.log.loadFileAsString());
    CHECK (juce::Time::getMillisecondCounterHiRes() - started > 500.0);   // (it waited)
    CHECK (helper.getExitCode() == 0);
    CHECK (to.getChildFile ("Contents/x86_64-linux/Paragon PR7-D.so").loadFileAsString() == "new");
    CHECK (plan.log.loadFileAsString().contains ("Copied."));
}
#endif

TEST_CASE ("UPDATES 0.96.0: the Windows helper runs through cmd.exe, its path quoted twice", "[updates]")
{
    CHECK (helperCommandLine ("C:\\Users\\me\\Documents\\Paragon\\Paragon PR7-D\\Updates\\update.cmd")
           == "/d /c \"\"C:\\Users\\me\\Documents\\Paragon\\Paragon PR7-D\\Updates\\update.cmd\"\"");
}

TEST_CASE ("UPDATES 0.96.0: the panel and SETTINGS' key, with the answer handed in", "[updates][ui]")
{
    ParagonX1AudioProcessor processor;
    MainView view (processor);
    view.setSize (MainView::width, MainView::height);
    auto& panel = view.getUpdatePanel();
    auto& settings = view.getSettingsPage();
    CHECK (settings.getCheckUpdatesKey().getButtonText() == "CHECK FOR UPDATES");
    CHECK (! panel.isVisible());
    CHECK (! panel.checkIfDue());   // (never in tests: no settings file)
    CHECK (! panel.isChecking());
    const auto all = releases();

    // A quiet check finding nothing: nothing shown, nothing lit.
    panel.showAnswer (answerFrom (sourceAt ("0.97.0"), all), true);
    CHECK (! panel.isVisible());
    CHECK (! panel.isLit());

    // A quiet check finding a newer one: SETTINGS' key lit, no panel.
    panel.showAnswer (answerFrom (sourceAt ("0.96.0"), all), true);
    CHECK (! panel.isVisible());
    CHECK (panel.isLit());
    CHECK (settings.getCheckUpdatesKey().getButtonText() == "UPDATE READY: 0.97.0");
    CHECK (settings.getCheckUpdatesKey().getToggleState());

    // The key pressed: the answer the quiet check found, at once, with the notes and the three choices.
    settings.getCheckUpdatesKey().onClick();
    CHECK (panel.isVisible());
    CHECK (! panel.isChecking());
    CHECK (panel.getState() == UpdatePanel::State::ready);
    CHECK (panel.getTitle() == "0.97.0 IS READY");
    CHECK (panel.getNotes().contains ("Bold news."));
    CHECK (panel.getUpdateKey().isVisible());
    CHECK (panel.getDownloadKey().isVisible());
    CHECK (panel.getLaterKey().isVisible());
    CHECK (panel.getLaterKey().getButtonText() == "LATER");
    CHECK (panel.getBounds().getCentre() == view.getLocalBounds().getCentre());
    panel.getLaterKey().onClick();
    CHECK (! panel.isVisible());
    CHECK (panel.isLit());   // (still known)

    // Up to date: the key goes out; failed: why.
    panel.showAnswer (answerFrom (sourceAt ("0.97.0"), all), false);
    CHECK (panel.getState() == UpdatePanel::State::upToDate);
    CHECK (panel.getTitle() == "UP TO DATE: " + juce::String (JucePlugin_VersionString));
    CHECK (! panel.getUpdateKey().isVisible());
    CHECK (panel.getAgainKey().isVisible());
    CHECK (! panel.isLit());
    CHECK (settings.getCheckUpdatesKey().getButtonText() == "CHECK FOR UPDATES");
    Answer failed;
    failed.error = "Couldn't reach GitHub";
    panel.showAnswer (failed, false);
    CHECK (panel.getState() == UpdatePanel::State::failed);
    CHECK (panel.getSubtitle().contains ("COULDN'T REACH GITHUB"));

    // CHECK EVERY DAY: on at first; with no settings file it can't be turned off (tests only), with one it can.
    CHECK (settings.getAutoUpdatesKey().getToggleState());
    TestSettings file;
    CHECK (pr7dupdates::settings::autoCheck());
    settings.getAutoUpdatesKey().onClick();
    CHECK (! pr7dupdates::settings::autoCheck());
    CHECK (! settings.getAutoUpdatesKey().getToggleState());
    CHECK (! panel.checkIfDue());   // (off: no check)
    settings.getAutoUpdatesKey().onClick();
    CHECK (pr7dupdates::settings::autoCheck());
}

TEST_CASE ("UPDATES 0.96.0: the quiet check at most once a day", "[updates]")
{
    TestSettings file;
    UpdatePanel panel;
    // Checked an hour ago: not again.
    pr7dupdates::settings::set ("updateCheckLast", juce::String (juce::Time::currentTimeMillis() - 3600 * 1000));
    CHECK (! panel.checkIfDue());
    CHECK (! panel.isChecking());
    // (Due a day later: not run here, it would ask GitHub. The stamp's arithmetic is checked by the hour case above.)
}

TEST_CASE ("UPDATES 0.96.0: UPDATED TO x.y.z once after the version went up, or why it didn't install", "[updates]")
{
    TestSettings file;
    namespace settings = pr7dupdates::settings;
    const juce::String current (JucePlugin_VersionString);
    {
        // The first window ever: nothing to say, the version noted.
        UpdatePanel panel;
        panel.afterLoad();
        CHECK (! panel.isVisible());
        CHECK (settings::get ("updateLastVersion") == current);
    }
    {
        // The last window was an older version: UPDATED TO, once.
        settings::set ("updateLastVersion", "0.1.0");
        settings::set ("updatePending", current);
        settings::set ("updatePendingPid", "1");
        UpdatePanel panel;
        panel.afterLoad();
        CHECK (panel.isVisible());
        CHECK (panel.getState() == UpdatePanel::State::installed);
        CHECK (panel.getTitle() == "UPDATED TO " + current);
        CHECK (settings::get ("updatePending").isEmpty());
        UpdatePanel again;
        again.afterLoad();
        CHECK (! again.isVisible());
    }
    {
        // An update left for the DAW, the same DAW still open (another window): nothing yet.
        settings::set ("updatePending", "9.9.9");
        settings::set ("updatePendingPid", juce::String (currentProcessId()));
        UpdatePanel panel;
        panel.afterLoad();
        CHECK (! panel.isVisible());
        CHECK (settings::get ("updatePending") == "9.9.9");
    }
    {
        // The DAW closed and opened again (another process), the version the same: it didn't install, the log says why.
        settings::set ("updatePendingPid", juce::String (currentProcessId() + 1));
        UpdatePanel panel;
        panel.afterLoad();
        CHECK (panel.isVisible());
        CHECK (panel.getState() == UpdatePanel::State::notInstalled);
        CHECK (panel.getTitle() == "THE UPDATE TO 9.9.9 DIDN'T INSTALL");
        CHECK (panel.getSubtitle().contains ("UPDATE LOG.TXT"));
        CHECK (panel.getFolderKey().isVisible());
        CHECK (settings::get ("updatePending").isEmpty());
    }
}

TEST_CASE ("UPDATES 0.96.0: GitHub really asked (needs the internet)", "[.updates-live]")
{
    auto source = pr7dupdates::source();
    source.currentVersion = "0.1.0";
    const auto answer = checkReleases (source);
    INFO (answer.error);
    REQUIRE (answer.reached);
    CHECK (answer.newer);
    REQUIRE (answer.asset.has_value());
    CHECK (answer.asset->size > 1000000);
    std::printf ("Newest: %s, %d newer releases, this computer's zip: %s (%lld bytes)\n", answer.newest.toRawUTF8(),
                 (int) answer.since.size(), answer.asset->name.toRawUTF8(), (long long) answer.asset->size);
}

//==============================================================================
// GitHub's web pages when its API says no (Updates.cpp, the family's copy): the API answers 60 requests an hour
// per internet address, shared by every family app on the computer and PR7-U, which asks for all of them at once.
TEST_CASE ("Updates: the web pages stand in when GitHub's API says no", "[updates]")
{
    using namespace paragon::updates;
    const juce::String repo = "ARYEZ/Paragon-Example";

    // The latest release's page names its tag; a repository without one shows its releases list instead.
    REQUIRE (tagFromReleasePage ("<head><meta property=\"og:url\" content=\"/ARYEZ/Paragon-Example/releases/tag/v1.4.0\" />")
             == "v1.4.0");
    REQUIRE (tagFromReleasePage ("<meta property=\"og:url\" content=\"/ARYEZ/Paragon-Example/releases\" />").isEmpty());
    REQUIRE (tagFromReleasePage ("<html>nothing</html>").isEmpty());

    // The files list: every download link once (sizes aren't on the page).
    const auto files = assetsFromFilesList (
        "<a href=\"/ARYEZ/Paragon-Example/releases/download/v1.4.0/Example-v1.4.0-Windows-VST3.zip\" rel=\"nofollow\">"
        "<a href=\"/ARYEZ/Paragon-Example/releases/download/v1.4.0/Example-v1.4.0-Windows-VST3.zip\">"
        "<a href=\"/ARYEZ/Paragon-Example/archive/refs/tags/v1.4.0.zip\">"
        "<a href=\"/ARYEZ/Paragon-Example/releases/download/v1.4.0/Example-v1.4.0-Linux-VST3.zip\">");
    REQUIRE (files.size() == 2);
    CHECK (files[0].name == "Example-v1.4.0-Windows-VST3.zip");
    CHECK (files[0].url == "https://github.com/ARYEZ/Paragon-Example/releases/download/v1.4.0/Example-v1.4.0-Windows-VST3.zip");
    CHECK (files[0].size == 0);

    // The tag's CHANGELOG.md: each version's notes; nothing newer than the tag; the files on the tag's release.
    const juce::String changelog = "# Changelog\n\n## 1.5.0\n\n- Not out yet\n\n## 1.4.0\n\n- **New** sound\n- A fix\n\n"
                                   "## 1.3.2\n\n- Older\n\n## 1.2.0\n\n- Oldest\n";
    const auto releases = releasesFromChangelog (changelog, "v1.4.0", files, repo);
    REQUIRE (releases.size() == 3);
    CHECK (releases[0].version == "1.4.0");
    CHECK (releases[0].notes == "- **New** sound\n- A fix");
    CHECK (releases[0].page == "https://github.com/ARYEZ/Paragon-Example/releases/tag/v1.4.0");
    CHECK (releases[0].assets.size() == 2);
    CHECK (releases[1].version == "1.3.2");
    CHECK (releases[1].assets.empty());

    // The answer from them is the API's: every newer version's notes, the zip for this computer.
    UpdateSource source;
    source.repository = repo;
    source.product = "Paragon Example";
    source.currentVersion = "1.3.0";
    source.windowsAsset = "-Windows-VST3.zip";
    source.linuxAsset = "-Linux-VST3.zip";
    const auto answer = answerFrom (source, releases, Platform::windows);
    CHECK (answer.reached);
    CHECK (answer.newer);
    CHECK (answer.newest == "1.4.0");
    CHECK (answer.since.size() == 2);
    REQUIRE (answer.asset.has_value());
    CHECK (answer.asset->name == "Example-v1.4.0-Windows-VST3.zip");
    CHECK (answer.notesText().contains ("1.3.2"));

    // A CHANGELOG without the tag's section (or none at all): the release is still offered, without notes.
    const auto bare = releasesFromChangelog ({}, "v2.0.0", files, repo);
    REQUIRE (bare.size() == 1);
    CHECK (bare[0].version == "2.0.0");
    CHECK (bare[0].assets.size() == 2);

    CHECK (source.latestPageUrl() == "https://github.com/ARYEZ/Paragon-Example/releases/latest");
    CHECK (source.filesListUrl ("v1.4.0") == "https://github.com/ARYEZ/Paragon-Example/releases/expanded_assets/v1.4.0");
    CHECK (source.changelogUrl ("v1.4.0") == "https://raw.githubusercontent.com/ARYEZ/Paragon-Example/v1.4.0/CHANGELOG.md");
}
