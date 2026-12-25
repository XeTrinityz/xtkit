#pragma once

#include <string>
#include <string_view>

// Tells the player when a newer version of the mod is out. It asks GitHub for the latest release of the mod's repo, once
// each time the game starts, and only ever shows a note and a button that opens the download page.
namespace xt::update
{
    // Before the pages are added. Where the player gets the mod, like its page on Nexus. Empty means the mod never checks.
    void SetPage(std::string_view url);
    const std::string& Page();

    // Asks on a thread of its own. Does nothing without a page or after the first time.
    void Check();
    // Waits for a check that's still going, which gives up after a few seconds.
    void Stop();

    // GitHub's reply about a release. Any thread.
    void Read(std::string_view reply);
    // The newer version, like "1.4.0", or empty while there's none. Any thread.
    std::string Found();
}
