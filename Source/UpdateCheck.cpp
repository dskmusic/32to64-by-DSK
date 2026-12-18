#include "UpdateCheck.h"
#include "Config.h"

namespace s2t
{
bool autoCheckDue()
{
    const auto& c = Config::get();
    return c.checkUpdates && juce::Time::currentTimeMillis() - c.lastUpdateCheck > 24LL * 3600 * 1000;
}

void checkForUpdates (std::function<void (bool, const juce::String&, const juce::String&)> onResult)
{
    juce::Thread::launch ([onResult]
    {
        bool ok = false;
        juce::String version, url;
        auto stream = juce::URL ("https://api.github.com/repos/dskmusic/32to64-by-DSK/releases/latest")
                          .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                  .withExtraHeaders ("User-Agent: 32to64-update-check\r\nAccept: application/vnd.github+json\r\n")
                                                  .withConnectionTimeoutMs (6000));
        if (stream != nullptr)
        {
            const auto json = juce::JSON::parse (stream->readEntireStreamAsString());
            const auto tag = json.getProperty ("tag_name", {}).toString();
            if (tag.isNotEmpty())
            {
                ok = true;
                if (Config::isNewerVersion (tag, kVersion))
                {
                    version = tag.trimCharactersAtStart ("vV");
                    url = json.getProperty ("html_url", {}).toString();
                    if (! url.startsWith ("https://github.com/")) url = "https://github.com/dskmusic/32to64-by-DSK/releases/latest";
                }
            }
        }
        juce::MessageManager::callAsync ([=]
        {
            if (ok) { auto& c = Config::get(); c.lastUpdateCheck = juce::Time::currentTimeMillis(); c.save(); }
            onResult (ok, version, url);
        });
    });
}
}
