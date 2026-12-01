#include <catch2/catch_session.hpp>
#include <juce_events/juce_events.h>

#include "ui/UpdatePanel.h"

int main (int argc, char* argv[])
{
    // JUCE classes such as AudioProcessorValueTreeState expect the message
    // manager to exist, as it does inside a real host.
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;
    // CHECK FOR UPDATES (0.96.0): no settings file in tests (never the real one), so no quiet check asks GitHub.
    pr7dupdates::settings::useFileForTests (std::nullopt);
    return Catch::Session().run (argc, argv);
}
