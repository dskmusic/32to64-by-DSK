#include "Config.h"
#include "Lang.h"
#include "PeInfo.h"

namespace s2t
{
using CS = juce::LookAndFeel_V4::ColourScheme;

void S2TLookAndFeel::setDark (bool dark)
{
    auto cs = dark ? getDarkColourScheme() : getLightColourScheme();
    cs.setUIColour (CS::highlightedFill, accent());
    if (dark)
    {
        cs.setUIColour (CS::windowBackground, juce::Colour (0xff1c1c22));
        cs.setUIColour (CS::widgetBackground, juce::Colour (0xff282830));
        cs.setUIColour (CS::menuBackground,   juce::Colour (0xff23232b));
        cs.setUIColour (CS::defaultText,      juce::Colour (0xffe8e8ee));
    }
    setColourScheme (cs);
}

juce::Array<juce::File> unzipPlugins (const juce::File& zip, const juce::File& dest, juce::String& error)
{
    juce::Array<juce::File> found;
    juce::ZipFile z (zip);
    bool safeNames = z.getNumEntries() > 0;
    for (int i = 0; i < z.getNumEntries(); ++i)
    {
        const auto n = z.getEntry (i)->filename;
        if (n.contains ("..") || n.startsWithChar ('/') || n.startsWithChar ('\\') || n.contains (":")) safeNames = false; // zip-slip
    }
    if (! safeNames) { error = tr ("El ZIP está vacío o tiene rutas no válidas."); return found; }

    dest.deleteRecursively(); // si falla (plugin de una apertura anterior en uso) se sobrescribe lo que se pueda
    dest.createDirectory();
    const bool unzipped = z.uncompressTo (dest, true).wasOk();

    for (auto& c : dest.findChildFiles (juce::File::findFilesAndDirectories, true, "*.vst3;*.dll"))
    {
        bool insideBundle = false; // dlls internos de un .vst3: no son plugins aparte
        for (auto p = c.getParentDirectory(); p != dest && p != p.getParentDirectory(); p = p.getParentDirectory())
            if (p.hasFileExtension ("vst3")) { insideBundle = true; break; }
        if (! insideBundle) found.add (c);
    }
    if (found.isEmpty()) error = tr (unzipped ? "No se encontró ningún plugin VST dentro del ZIP." : "No se pudo descomprimir el ZIP.");
    return found;
}

static juce::TextLayout tipLayout (const juce::String& text)
{
    juce::AttributedString s;
    s.setJustification (juce::Justification::topLeft);
    s.setWordWrap (juce::AttributedString::byChar); // rutas largas sin espacios
    s.append (text, juce::FontOptions (10.5f), juce::Colour (0xffb4b4c0));
    juce::TextLayout l;
    l.createLayout (s, 230.0f); // más cuadrado y discreto: crece hacia abajo, no hacia la derecha
    return l;
}

juce::Rectangle<int> S2TLookAndFeel::getTooltipBounds (const juce::String& text, juce::Point<int> screenPos, juce::Rectangle<int> parentArea)
{
    const auto l = tipLayout (text);
    const int w = (int) std::ceil (l.getWidth()) + 14, h = (int) std::ceil (l.getHeight()) + 10;
    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 18,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 14, w, h)
        .constrainedWithin (parentArea);
}

void S2TLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    g.setColour (juce::Colour (0xe6181820));
    g.fillRoundedRectangle (0.0f, 0.0f, (float) width, (float) height, 4.0f);
    g.setColour (juce::Colour (0x40ffffff));
    g.drawRoundedRectangle (0.5f, 0.5f, (float) width - 1.0f, (float) height - 1.0f, 4.0f, 1.0f);
    tipLayout (text).draw (g, juce::Rectangle<float> (7.0f, 5.0f, (float) width - 14.0f, (float) height - 10.0f));
}

// ---------------------------------------------------------------- escaneo

class Config::ScanThread : public juce::Thread
{
public:
    explicit ScanThread (Config& c) : juce::Thread ("s2t-scan"), cfg (c), folders (c.folders), excluded (c.excluded) {}

    void run() override
    {
        for (const auto& f : folders)
        {
            if (threadShouldExit()) break;
            visit (juce::File (f), 0);
        }
        auto sorter = [] (const PluginEntry& a, const PluginEntry& b) { return a.name.compareIgnoreCase (b.name) < 0; };
        std::sort (found.begin(), found.end(), sorter);

        const bool cancelled = threadShouldExit();
        juce::MessageManager::callAsync ([&cfg = cfg, res = found, cancelled, n = found.size()]
        {
            if (! cancelled) cfg.plugins = juce::Array<PluginEntry> (res.data(), (int) res.size());
            {
                const juce::ScopedLock sl (cfg.statusLock);
                cfg.scanStatus = cancelled ? s2t::tr ("Escaneo cancelado")
                                           : juce::String (n) + s2t::tr (" plugins encontrados");
            }
            cfg.scanning = false;
            if (! cancelled) cfg.save();
            cfg.sendChangeMessage();
        });
    }

private:
    void setStatus (const juce::String& s)
    {
        const juce::ScopedLock sl (cfg.statusLock);
        cfg.scanStatus = s;
    }

    void visit (const juce::File& dir, int depth)
    {
        if (! dir.isDirectory() || depth > 5) return;
        setStatus (s2t::tr ("Escaneando: ") + dir.getFileName());
        cfg.sendChangeMessage(); // ponytail: ChangeBroadcaster es asíncrono y colapsa mensajes; no hace falta throttle

        for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFilesAndDirectories))
        {
            if (threadShouldExit()) return;
            const auto f = e.getFile();
            if (f.hasFileExtension ("vst3"))
                addVst3 (f);
            else if (e.isDirectory())
                visit (f, depth + 1);
            else if (f.hasFileExtension ("dll") && s2t::exportsVst2Entry (f.getFullPathName().toWideCharPointer()))
                addVst2 (f);
        }
    }

    bool known (const juce::File& f) const
    {
        if (excluded.contains (f.getFullPathName())) return true;
        for (auto& p : found) if (p.path == f.getFullPathName()) return true;
        return false;
    }

    void addVst3 (const juce::File& f)
    {
        if (known (f)) return;
        const auto arch = s2t::detectPluginArch (f.getFullPathName().toWideCharPointer());
        if (arch != s2t::Arch::X64 && arch != s2t::Arch::X86) return;

        PluginEntry p;
        p.path = f.getFullPathName();
        p.name = f.getFileNameWithoutExtension();
        p.is64 = arch == s2t::Arch::X64;

        const auto info = f.getChildFile ("Contents").getChildFile ("Resources").getChildFile ("moduleinfo.json");
        if (info.existsAsFile())
        {
            const auto j = juce::JSON::parse (info);
            if (j.isObject())
            {
                if (j["Name"].toString().isNotEmpty()) p.name = j["Name"].toString();
                p.vendor = j["Factory Info"]["Vendor"].toString();
                bool sawInst = false, sawFx = false;
                if (auto* classes = j["Classes"].getArray())
                    for (auto& c : *classes)
                    {
                        if (c["Category"].toString() != "Audio Module Class") continue;
                        const auto cats = c["Sub Categories"].toString() + juce::JSON::toString (c["Sub Categories"]);
                        if (cats.containsIgnoreCase ("Instrument")) sawInst = true; else sawFx = true;
                    }
                p.instrument = sawInst ? 1 : (sawFx ? 0 : -1);
            }
        }
        found.push_back (p);
    }

    void addVst2 (const juce::File& f)
    {
        if (known (f)) return;
        const auto arch = s2t::detectPluginArch (f.getFullPathName().toWideCharPointer());
        if (arch != s2t::Arch::X64 && arch != s2t::Arch::X86) return;
        PluginEntry p;
        p.path = f.getFullPathName();
        p.name = f.getFileNameWithoutExtension();
        p.is64 = arch == s2t::Arch::X64;
        p.isVst2 = true;
        found.push_back (p);
    }

    Config& cfg;
    juce::StringArray folders, excluded;
    std::vector<PluginEntry> found;
};

// ---------------------------------------------------------------- config

Config& Config::get()
{
    static Config* instance = new Config(); // lo libera DeletedAtShutdown
    return *instance;
}

Config::Config() { load(); }

Config::~Config()
{
    if (thread) thread->stopThread (3000);
}

juce::File Config::dir() const
{
    const auto over = juce::SystemStats::getEnvironmentVariable ("S2T_CONFIG_DIR", {}); // solo tests
    auto d = over.isNotEmpty() ? juce::File (over)
                               : juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("DSK").getChildFile (kFx ? "32to64 FX" : "32to64"); // el FX tiene su propia lista y ajustes (dos DLL no deben pisarse el archivo)
    d.createDirectory();
    return d;
}

void Config::load()
{
    if (auto xml = juce::XmlDocument::parse (dir().getChildFile ("settings.xml")))
    {
        dark = xml->getBoolAttribute ("dark", true);
        showSidebar = xml->getBoolAttribute ("sidebar", true);
        showKeyboard = xml->getBoolAttribute ("keyboard", true);
        recMp3 = xml->getBoolAttribute ("recmp3", false);
        mp3Kbps = xml->getIntAttribute ("kbps", 192);
        lang = xml->getStringAttribute ("lang", "auto");
        rememberLast = xml->getBoolAttribute ("remember", true);
        winMax = xml->getBoolAttribute ("winmax", false);
        checkUpdates = xml->getBoolAttribute ("updates", true);
        lastUpdateCheck = xml->getStringAttribute ("lastcheck", "0").getLargeIntValue();
        listFilter = juce::jlimit (0, 5, xml->getIntAttribute ("filter", 0));
        hideDuplicates = xml->getBoolAttribute ("hidedups", false);
        autoRestart = xml->getBoolAttribute ("autorestart", true);
        presetFavorites.clear();
        if (auto* pf = xml->getChildByName ("PresetFavs")) for (auto* e : pf->getChildIterator()) presetFavorites.add (e->getStringAttribute ("key"));
        favorites.clear();
        if (auto* fv = xml->getChildByName ("Favorites")) for (auto* e : fv->getChildIterator()) favorites.add (e->getStringAttribute ("path"));
        folders.clear(); excluded.clear();
        if (auto* f = xml->getChildByName ("Folders")) for (auto* e : f->getChildIterator()) folders.add (e->getStringAttribute ("path"));
        if (auto* x = xml->getChildByName ("Excluded")) for (auto* e : x->getChildIterator()) excluded.add (e->getStringAttribute ("path"));
    }
    else
    {
        // Primera vez: carpetas habituales (solo las que existen). No se escanea nada automáticamente.
        for (auto d : { "C:\\Program Files\\Common Files\\VST3", "C:\\Program Files\\VSTPlugins",
                        "C:\\Program Files\\Steinberg\\VSTPlugins", "C:\\Program Files\\Common Files\\VST2",
                        "C:\\Program Files (x86)\\Common Files\\VST3", "C:\\Program Files (x86)\\VSTPlugins",
                        "C:\\Program Files (x86)\\Steinberg\\VSTPlugins", "C:\\Program Files (x86)\\Common Files\\VST2" })
            if (juce::File (d).isDirectory()) folders.add (d);
    }

    plugins.clear();
    if (auto xml = juce::XmlDocument::parse (dir().getChildFile ("plugins.xml")))
        for (auto* e : xml->getChildIterator())
        {
            PluginEntry p;
            p.name = e->getStringAttribute ("name"); p.path = e->getStringAttribute ("path");
            p.vendor = e->getStringAttribute ("vendor"); p.is64 = e->getBoolAttribute ("is64", true);
            p.isVst2 = e->getBoolAttribute ("vst2"); p.instrument = e->getIntAttribute ("inst", -1);
            if (p.path.isNotEmpty() && ! excluded.contains (p.path)) plugins.add (p);
        }
}

void Config::save() const
{
    juce::XmlElement s ("Settings");
    s.setAttribute ("dark", dark);
    s.setAttribute ("sidebar", showSidebar);
    s.setAttribute ("keyboard", showKeyboard);
    s.setAttribute ("recmp3", recMp3);
    s.setAttribute ("kbps", mp3Kbps);
    s.setAttribute ("lang", lang);
    s.setAttribute ("remember", rememberLast);
    s.setAttribute ("winmax", winMax);
    s.setAttribute ("updates", checkUpdates);
    s.setAttribute ("lastcheck", juce::String (lastUpdateCheck));
    s.setAttribute ("filter", listFilter);
    s.setAttribute ("hidedups", hideDuplicates);
    s.setAttribute ("autorestart", autoRestart);
    auto* pf = s.createNewChildElement ("PresetFavs");
    for (auto& k : presetFavorites) pf->createNewChildElement ("F")->setAttribute ("key", k);
    auto* fv = s.createNewChildElement ("Favorites");
    for (auto& d : favorites) fv->createNewChildElement ("F")->setAttribute ("path", d);
    auto* f = s.createNewChildElement ("Folders");
    for (auto& d : folders) f->createNewChildElement ("F")->setAttribute ("path", d);
    auto* x = s.createNewChildElement ("Excluded");
    for (auto& d : excluded) x->createNewChildElement ("F")->setAttribute ("path", d);
    s.writeTo (dir().getChildFile ("settings.xml"));

    juce::XmlElement l ("Plugins");
    for (auto& p : plugins)
    {
        auto* e = l.createNewChildElement ("P");
        e->setAttribute ("name", p.name); e->setAttribute ("path", p.path); e->setAttribute ("vendor", p.vendor);
        e->setAttribute ("is64", p.is64); e->setAttribute ("vst2", p.isVst2); e->setAttribute ("inst", p.instrument);
    }
    l.writeTo (dir().getChildFile ("plugins.xml"));
}

void Config::startScan()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (scanning.exchange (true)) return;
    if (thread) thread->stopThread (3000);
    thread = std::make_unique<ScanThread> (*this);
    { const juce::ScopedLock sl (statusLock); scanStatus = s2t::tr ("Escaneando…"); }
    thread->startThread();
    sendChangeMessage();
}

void Config::cancelScan()
{
    if (thread) thread->signalThreadShouldExit();
}

juce::String Config::getScanStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return scanStatus;
}

void Config::removePlugin (const juce::String& path)
{
    for (int i = plugins.size(); --i >= 0;) if (plugins[i].path == path) plugins.remove (i);
    excluded.addIfNotAlreadyThere (path);
    save();
    sendChangeMessage();
}

void Config::setFavorite (const juce::String& path, bool on)
{
    if (on) favorites.addIfNotAlreadyThere (path); else favorites.removeString (path);
    save();
    sendChangeMessage();
}

void Config::setPresetFavorite (const juce::String& key, bool on)
{
    if (on) presetFavorites.addIfNotAlreadyThere (key); else presetFavorites.removeString (key);
    save();
}

juce::String Config::findByFileName (const juce::String& fileName) const
{
    for (auto& p : plugins)
        if (juce::File (p.path).getFileName().equalsIgnoreCase (fileName) && juce::File (p.path).exists()) return p.path;
    return {};
}

bool Config::isNewerVersion (const juce::String& a, const juce::String& b)
{
    auto parts = [] (juce::String v) { return juce::StringArray::fromTokens (v.trimCharactersAtStart ("vV").upToFirstOccurrenceOf ("-", false, false), ".", {}); };
    const auto pa = parts (a), pb = parts (b);
    for (int i = 0; i < juce::jmax (pa.size(), pb.size()); ++i)
    {
        const int x = i < pa.size() ? pa[i].getIntValue() : 0, y = i < pb.size() ? pb[i].getIntValue() : 0;
        if (x != y) return x > y;
    }
    return false;
}

void Config::restoreExcluded()
{
    excluded.clear();
    save();
    sendChangeMessage();
}
} // namespace s2t
