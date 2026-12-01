#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "engine/Updates.h"
#include "ui/ProgressBox.h"

#include <optional>

// CHECK FOR UPDATES (0.96.0, the owner's ask for every PR7 plug-in, after the studio's 0.296.0-0.299.1).
//
// engine/Updates.h / .cpp are PR7-S's (commit e2c3800, 0.299.1), copied unchanged: asking GitHub, comparing versions,
// the notes, downloading, unpacking and the helper script. What's PR7-D's is here: its `UpdateSource`, where its
// .vst3 bundle is, its settings, and the panel.
//
// A plug-in can't replace itself while the DAW has it loaded (Windows locks the module), so UPDATE unpacks the zip and
// starts the helper script: it waits for the DAW's process (the plug-in's own process id is the DAW's) to end, then
// copies the new "Paragon PR7-D.vst3" over the loaded one. It restarts nothing. When the bundle's folder can't be
// written (C:\Program Files\Common Files\VST3 without admin rights) the panel says so and opens the unpacked folder,
// to copy by hand.
namespace pr7dupdates
{
    constexpr auto bundleName = "Paragon PR7-D.vst3";

    // PR7-D's releases: ARYEZ/Paragon-PR7-D, "ParagonPR7-D-vX-Windows-VST3.zip" / "-Linux-VST3.zip" (no macOS build),
    // downloaded into Documents/Paragon/Paragon PR7-D/Updates.
    paragon::updates::UpdateSource source();

    // The .vst3 bundle a module is inside: its nearest folder named *.vst3 above it (Windows: the module is
    // "<bundle>/Contents/x86_64-win/Paragon PR7-D.vst3", Linux "<bundle>/Contents/x86_64-linux/Paragon PR7-D.so").
    // None when the module isn't inside one (a test program, a single-file VST3); "~/.vst3" (Linux's VST3 folder) isn't one.
    juce::File bundleOf (const juce::File& module);
    juce::File loadedBundle();   // this module's (juce::File::currentExecutableFile inside a plug-in is the module)

    // The DAW, for "THE UPDATE INSTALLS WHEN YOU CLOSE <DAW>": its program's name in capitals, else "YOUR DAW".
    juce::String hostName();

    // The settings, in PR7-D's settings file (beside the finish's): CHECK EVERY DAY, the last check, the version last
    // opened, an update waiting for the DAW to close.
    namespace settings
    {
        // Tests: a file of their own, or none at all (nothing read or written; the quiet check never runs).
        void useFileForTests (std::optional<juce::File>);
        bool none();
        juce::String get (const juce::String& key, const juce::String& otherwise = {});
        void set (const juce::String& key, const juce::String& value);
        bool autoCheck();          // on at first
        void setAutoCheck (bool);
    }
}

// The update panel: over the window (a child of MainView, like the progress box), in the progress box's look. It
// shows the answer of a check, the notes of every newer version, and UPDATE / DOWNLOAD ONLY / LATER; the download
// itself goes through MainView's progress box (its bar and CANCEL).
class UpdatePanel final : public juce::Component
{
public:
    enum class State { checking, upToDate, ready, failed, downloaded, installPending, notWritable, installed, notInstalled };

    UpdatePanel();
    ~UpdatePanel() override;

    // CHECK FOR UPDATES: asks GitHub on a thread of its own, the panel showing CHECKING... meanwhile. After a quiet
    // check found one (the key lit) its answer shows at once.
    void checkNow();
    // The quiet check when the editor opens: at most once a day, when CHECK EVERY DAY is on. Lights the key, shows
    // nothing. True when it started one.
    bool checkIfDue();
    bool isChecking() const noexcept { return checkJob != nullptr && ! checkJob->isFinished(); }
    // A check's answer (the tests hand one in). Quiet: only the key lit when there's a newer one.
    void showAnswer (const paragon::updates::Answer&, bool quiet);
    // When a window opens: "UPDATED TO x.y.z" once when the version went up since the last one opened, or "THE UPDATE
    // DIDN'T INSTALL" when one was left for a DAW that has closed since and the version didn't change.
    void afterLoad();

    bool isLit() const noexcept { return lit; }
    juce::String getReadyVersion() const { return readyAnswer.has_value() ? readyAnswer->newest : juce::String(); }
    std::function<void()> onLitChanged;                 // (SETTINGS' key follows it)
    std::function<void (ProgressBox::Job)> showProgress; // (MainView's progress box, for the download)

    // For tests.
    State getState() const noexcept { return state; }
    juce::String getTitle() const { return title; }
    juce::String getSubtitle() const { return subtitle; }
    juce::String getNotes() const { return notes.getText(); }
    juce::TextButton& getUpdateKey() noexcept { return updateKey; }
    juce::TextButton& getDownloadKey() noexcept { return downloadKey; }
    juce::TextButton& getLaterKey() noexcept { return laterKey; }
    juce::TextButton& getAgainKey() noexcept { return againKey; }
    juce::TextButton& getFolderKey() noexcept { return folderKey; }
    // What UPDATE does with a downloaded zip: unpacks it next to it, then starts the helper, or says why not. Blocking
    // here (UPDATE runs it on a thread); `bundle` is where the loaded plug-in is.
    struct Installed
    {
        bool started = false, notWritable = false;
        juce::String error;
        juce::File unpacked, helper;
    };
    static Installed install (const juce::File& zip, const juce::String& version, const juce::File& bundle,
                              const juce::File& folder, bool startIt = true);

    struct Downloaded
    {
        juce::File file;   // none: it failed or was cancelled (and nothing is left on disk)
        juce::String error;
    };

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void setState (State, const juce::String& title, const juce::String& subtitle);
    void setLit (bool);
    void download (bool thenInstall);
    void startInstall (const juce::File& zip, const juce::String& version);
    void installed (const Installed&, const juce::String& version);
    void showIt();
    void close() { setVisible (false); }

    State state = State::checking;
    juce::String title, subtitle;
    bool lit = false;
    std::optional<paragon::updates::Answer> readyAnswer;
    juce::File shownFolder;   // what OPEN FOLDER opens
    bool showWhenChecked = false;   // CHECK FOR UPDATES pressed while the quiet check was still asking
    juce::TextEditor notes;
    juce::TextButton updateKey { "UPDATE" }, downloadKey { "DOWNLOAD ONLY" }, laterKey { "LATER" },
                     againKey { "CHECK AGAIN" }, folderKey { "OPEN FOLDER" };

    // Last: they go first (each cancels and waits for its thread).
    std::unique_ptr<paragon::updates::Job<paragon::updates::Answer>> checkJob;
    std::unique_ptr<paragon::updates::Job<Downloaded>> downloadJob;
    std::unique_ptr<paragon::updates::Job<Installed>> installJob;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdatePanel)
};
