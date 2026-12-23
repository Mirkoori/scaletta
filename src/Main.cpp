// Scaletta 0.1: il motore (audio, MIDI, VST3) sta qui, l'interfaccia in ui/.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <BinaryData.h>
using namespace juce;

static constexpr int kSlots = 5;          // 0 = Maschine, 1..4 = tracce
static constexpr int kSteps = 16;

struct Event { int step, track, note, len; };           // track 0..3
struct Bar   { int sec = 0, bar = 0, trigger = -1; std::vector<Event> events; };
struct Route { int slot = -1; MidiOutput* out = nullptr; int channel = 1; };
struct Song  { double bpm = 124; std::vector<Bar> loop; Route routes[4]; int trigChannel = 1;
               std::vector<MidiOutput*> clockOuts; double offsetMs = 0; };

//==============================================================================
class Engine : public AudioIODeviceCallback, private AudioPlayHead
{
public:
    Engine()  { formats.addFormat (std::make_unique<VST3PluginFormat>()); }

    AudioDeviceManager devices;
    std::unique_ptr<AudioPluginInstance> plugins[kSlots];
    std::map<String, std::unique_ptr<MidiOutput>> outputs;
    AudioPluginFormatManager formats;
    std::atomic<bool> playing { false }, monitor { false };
    std::atomic<int> posBar { 0 }, posStep { 0 };

    MidiOutput* output (const String& id)
    {
        if (id.isEmpty()) return nullptr;
        auto& o = outputs[id];
        if (o == nullptr)
            if ((o = MidiOutput::openDevice (id)) != nullptr) o->startBackgroundThread();
        return o.get();
    }

    void setSong (std::shared_ptr<Song> s)
    {
        const ScopedLock l (lock);
        song = std::move (s);
    }

    void play()  { const ScopedLock l (lock); tick = 0; sample = 0; startNeeded = true; playing = true; }
    void stop()
    {
        const ScopedLock l (lock);
        if (! playing.exchange (false)) return;
        stopNeeded = true;
    }

    String loadPlugin (int slot, const File& file)
    {
        OwnedArray<PluginDescription> found;
        for (auto* f : formats.getFormats()) f->findAllTypesForFile (found, file.getFullPathName());
        if (found.isEmpty()) return "Non trovo un plugin VST3 in questo file.";
        auto* dev = devices.getCurrentAudioDevice();
        const double sr = dev ? dev->getCurrentSampleRate() : 48000.0;
        const int bs = dev ? dev->getCurrentBufferSizeSamples() : 512;
        String error;
        auto p = formats.createPluginInstance (*found[0], sr, bs, error);
        if (p == nullptr) return error;
        p->enableAllBuses();
        p->setPlayHead (this);
        p->prepareToPlay (sr, bs);
        const ScopedLock l (lock);
        plugins[slot] = std::move (p);
        return {};
    }

    void removePlugin (int slot)
    {
        std::unique_ptr<AudioPluginInstance> old;
        const ScopedLock l (lock);
        old = std::move (plugins[slot]);
    }

    void audioDeviceAboutToStart (AudioIODevice* d) override
    {
        const ScopedLock l (lock);
        rate = d->getCurrentSampleRate();
        latencyMs = 1000.0 * d->getOutputLatencyInSamples() / rate;
        for (auto& p : plugins)
            if (p) p->prepareToPlay (rate, d->getCurrentBufferSizeSamples());
        scratch.setSize (64, jmax (4096, d->getCurrentBufferSizeSamples()));
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                           int n, const AudioIODeviceCallbackContext&) override
    {
        for (int c = 0; c < numOut; ++c) FloatVectorOperations::clear (out[c], n);
        if (monitor)                                   // ingressi (synth) verso le uscite 1-2
            for (int c = 0; c < numIn && numOut > 0; ++c)
                FloatVectorOperations::add (out[c % jmin (2, numOut)], in[c], n);

        const ScopedLock l (lock);
        if (song == nullptr) return;

        MidiBuffer midi[kSlots];
        std::map<MidiOutput*, MidiBuffer> hw;
        auto send = [&] (const Route& r, const MidiMessage& m, int at)
        {
            if (r.slot >= 0)          midi[r.slot].addEvent (m, at);
            else if (r.out != nullptr) hw[r.out].addEvent (m, at);
        };

        if (stopNeeded)
        {
            for (auto& p : pending) send (p.route, MidiMessage::noteOff (p.route.channel, p.note), 0);
            pending.clear();
            for (auto* o : song->clockOuts) hw[o].addEvent (MidiMessage::midiStop(), 0);
            stopNeeded = false;
        }

        const bool run = playing && ! song->loop.empty() && rate > 0;
        const double samplesPerTick = rate * 60.0 / (song->bpm * 24.0);   // 24 tick per quarto
        blockPpq = tick / 24.0;

        if (run)
        {
            if (startNeeded) { for (auto* o : song->clockOuts) hw[o].addEvent (MidiMessage::midiStart(), 0); startNeeded = false; }
            const int ticksPerBar = 96, ticksPerStep = 6;
            for (; sample < n; sample += samplesPerTick, ++tick)
            {
                const int at = jlimit (0, n - 1, (int) sample);
                const int barIndex = (int) ((tick / ticksPerBar) % (int64) song->loop.size());
                const int inBar = (int) (tick % ticksPerBar);
                const auto& bar = song->loop[(size_t) barIndex];
                for (auto* o : song->clockOuts) hw[o].addEvent (MidiMessage::midiClock(), at);

                for (auto it = pending.begin(); it != pending.end();)
                    if (it->offTick <= tick) { send (it->route, MidiMessage::noteOff (it->route.channel, it->note), at); it = pending.erase (it); }
                    else ++it;

                // comando per Maschine: un quarto prima della parte che comincia
                if (inBar == ticksPerBar - 24)
                {
                    const auto& nx = song->loop[(size_t) ((barIndex + 1) % (int) song->loop.size())];
                    if (nx.sec != bar.sec && nx.trigger >= 0) midi[0].addEvent (MidiMessage::noteOn (song->trigChannel, nx.trigger, (uint8) 100), at);
                }
                if (tick == 0 && bar.trigger >= 0) midi[0].addEvent (MidiMessage::noteOn (song->trigChannel, bar.trigger, (uint8) 100), at);

                if (inBar % ticksPerStep == 0)
                {
                    const int step = inBar / ticksPerStep;
                    posBar = barIndex; posStep = step;
                    for (const auto& e : bar.events)
                        if (e.step == step)
                        {
                            const auto& r = song->routes[e.track];
                            send (r, MidiMessage::noteOn (r.channel, e.note, (uint8) 100), at);
                            pending.push_back ({ r, e.note, tick + jmax (1, e.len * ticksPerStep - 1) });
                        }
                }
            }
            sample -= n;
        }

        for (int i = 0; i < kSlots; ++i)
            if (auto* p = plugins[i].get())
            {
                const int chans = jmax (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), 2);
                if (chans > scratch.getNumChannels() || n > scratch.getNumSamples()) continue;
                AudioBuffer<float> buf (scratch.getArrayOfWritePointers(), chans, n);
                buf.clear();
                p->processBlock (buf, midi[i]);
                for (int c = 0; c < jmin (2, numOut, p->getTotalNumOutputChannels()); ++c)
                    FloatVectorOperations::add (out[c], buf.getReadPointer (c), n);
            }

        const double when = Time::getMillisecondCounterHiRes() + jmax (0.0, latencyMs + song->offsetMs);
        for (auto& [o, b] : hw) o->sendBlockOfMessages (b, when, rate);
    }

private:
    Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (song ? song->bpm : 124.0);
        p.setTimeSignature (TimeSignature { 4, 4 });
        p.setPpqPosition (blockPpq);
        p.setPpqPositionOfLastBarStart (std::floor (blockPpq / 4.0) * 4.0);
        p.setIsPlaying (playing.load());
        return p;
    }

    struct Pending { Route route; int note; int64 offTick; };
    CriticalSection lock;
    std::shared_ptr<Song> song;
    std::vector<Pending> pending;
    AudioBuffer<float> scratch;
    double rate = 0, latencyMs = 0, sample = 0, blockPpq = 0;
    int64 tick = 0;
    bool startNeeded = false, stopNeeded = false;
};

//==============================================================================
struct PluginWindow : DocumentWindow
{
    PluginWindow (AudioPluginInstance& p, std::function<void()> onClose)
        : DocumentWindow (p.getName(), Colours::black, DocumentWindow::closeButton), closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        if (auto* ed = p.createEditorIfNeeded()) setContentOwned (ed, true);
        else setContentOwned (new GenericAudioProcessorEditor (p), true);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
    }
    void closeButtonPressed() override { closed(); }
    std::function<void()> closed;
};

//==============================================================================
class MainComponent : public Component, private Timer
{
public:
    MainComponent()
    {
        dataDir.createDirectory();
        auto xml = parseXML (dataDir.getChildFile ("audio.xml"));
        engine.devices.initialise (32, 2, xml.get(), true);
        engine.devices.addAudioCallback (&engine);
        web = std::make_unique<WebBrowserComponent> (options());
        addAndMakeVisible (*web);
        web->goToURL (WebBrowserComponent::getResourceProviderRoot());
        setSize (1200, 820);
        startTimerHz (30);
    }

    ~MainComponent() override
    {
        engine.stop();
        Thread::sleep (80);                              // lascia uscire i note-off
        engine.devices.removeAudioCallback (&engine);
        for (auto& w : windows) w.reset();
    }

    void resized() override { web->setBounds (getLocalBounds()); }

private:
    using Done = WebBrowserComponent::NativeFunctionCompletion;

    static std::optional<WebBrowserComponent::Resource> resource (const String& path)
    {
        const auto name = path == "/" ? String ("index.html") : path.fromLastOccurrenceOf ("/", false, false);
        for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
            if (name == BinaryData::originalFilenames[i])
            {
                int size = 0;
                auto* d = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
                const auto* b = reinterpret_cast<const std::byte*> (d);
                return WebBrowserComponent::Resource { { b, b + size }, name.endsWith (".js") ? "text/javascript" : "text/html" };
            }
        return std::nullopt;
    }

    WebBrowserComponent::Options options()
    {
        return WebBrowserComponent::Options()
            .withBackend (WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2()
                                        .withUserDataFolder (File::getSpecialLocation (File::tempDirectory).getChildFile ("Scaletta")))
            .withNativeIntegrationEnabled()
            .withResourceProvider ([] (const String& p) { return resource (p); })
            .withNativeFunction ("midiOutputs", [] (const Array<var>&, Done done)
            {
                Array<var> list;
                for (auto& d : MidiOutput::getAvailableDevices())
                {
                    auto* o = new DynamicObject();
                    o->setProperty ("id", d.identifier); o->setProperty ("name", d.name);
                    list.add (var (o));
                }
                done (list);
            })
            .withNativeFunction ("setSong", [this] (const Array<var>& a, Done done) { setSong (a[0]); done (var()); })
            .withNativeFunction ("play",    [this] (const Array<var>&, Done done) { engine.play(); done (var()); })
            .withNativeFunction ("stop",    [this] (const Array<var>&, Done done) { engine.stop(); done (var()); })
            .withNativeFunction ("monitor", [this] (const Array<var>& a, Done done) { engine.monitor = (bool) a[0]; done (var()); })
            .withNativeFunction ("audioSettings", [this] (const Array<var>&, Done done) { audioSettings(); done (var()); })
            .withNativeFunction ("loadPlugin",    [this] (const Array<var>& a, Done done) { choosePlugin ((int) a[0], done); })
            .withNativeFunction ("openPlugin",    [this] (const Array<var>& a, Done done) { openPlugin ((int) a[0]); done (var()); })
            .withNativeFunction ("removePlugin",  [this] (const Array<var>& a, Done done)
            {
                const int s = slotOf (a[0]);
                windows[s].reset(); engine.removePlugin (s); files[s] = File(); missing[s] = var(); done (var());
            })
            .withNativeFunction ("autosave",    [this] (const Array<var>& a, Done done) { write (autosaveFile(), a[0].toString()); done (var()); })
            .withNativeFunction ("loadAutosave", [this] (const Array<var>&, Done done) { done (read (autosaveFile())); })
            .withNativeFunction ("saveSong",    [this] (const Array<var>& a, Done done) { chooseSong (true, a[0].toString(), done); })
            .withNativeFunction ("openSong",    [this] (const Array<var>&, Done done) { chooseSong (false, {}, done); });
    }

    static int slotOf (const var& v) { return jlimit (0, kSlots - 1, (int) v); }
    File autosaveFile() const { return dataDir.getChildFile ("autosave.scaletta"); }

    void setSong (const var& v)
    {
        auto s = std::make_shared<Song>();
        s->bpm = jlimit (40.0, 220.0, (double) v["bpm"]);
        s->offsetMs = (double) v["offsetMs"];
        s->trigChannel = jlimit (1, 16, (int) v["trigChannel"]);
        for (int i = 0; i < 4; ++i)
        {
            const var r = v["routes"][i];
            auto& out = s->routes[i];
            out.channel = jlimit (1, 16, (int) r["channel"]);
            const String dest = r["dest"].toString();
            if (dest == "vst") out.slot = i + 1;
            else out.out = engine.output (dest);
        }
        if (auto* c = v["clockOuts"].getArray())
            for (auto& id : *c)
                if (auto* o = engine.output (id.toString())) s->clockOuts.push_back (o);
        if (auto* loop = v["loop"].getArray())
            for (auto& b : *loop)
            {
                Bar bar;
                bar.sec = (int) b["sec"]; bar.bar = (int) b["bar"]; bar.trigger = (int) b["trigger"];
                if (auto* ev = b["events"].getArray())
                    for (auto& e : *ev)
                        bar.events.push_back ({ jlimit (0, kSteps - 1, (int) e[0]), jlimit (0, 3, (int) e[1]),
                                                jlimit (0, 127, (int) e[2]), jlimit (1, 64, (int) e[3]) });
                s->loop.push_back (std::move (bar));
            }
        engine.setSong (std::move (s));
    }

    void choosePlugin (int requested, Done done)
    {
        const int slot = slotOf (requested);
       #if JUCE_WINDOWS
        const File start ("C:\\Program Files\\Common Files\\VST3");
       #else
        const File start ("/Library/Audio/Plug-Ins/VST3");
       #endif
        chooser = std::make_unique<FileChooser> ("Scegli un plugin VST3", start, "*.vst3");
        chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles
                                | FileBrowserComponent::canSelectDirectories,
            [this, slot, done] (const FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (f == File()) { done (var()); return; }
                windows[slot].reset();
                const auto error = engine.loadPlugin (slot, f);
                auto* o = new DynamicObject();
                if (error.isEmpty()) { files[slot] = f; missing[slot] = var(); o->setProperty ("name", engine.plugins[slot]->getName()); openPlugin (slot); }
                else o->setProperty ("error", error);
                done (var (o));
            });
    }

    void openPlugin (int requested)
    {
        const int s = slotOf (requested);
        if (auto* p = engine.plugins[s].get())
        {
            if (windows[s] == nullptr)
            {
                // fuori dalla lambda: MSVC non risolve "this" nelle lambda annidate
                Component::SafePointer<MainComponent> safe (this);
                windows[s] = std::make_unique<PluginWindow> (*p, [safe, s]
                {
                    MessageManager::callAsync ([safe, s] { if (safe != nullptr) safe->windows[s].reset(); });
                });
            }
            windows[s]->toFront (true);
        }
    }

    // Il file .scaletta contiene il brano e lo stato dei plugin caricati.
    void write (const File& target, const String& ui)
    {
        auto* root = new DynamicObject();
        root->setProperty ("ui", ui);
        Array<var> list;
        for (int i = 0; i < kSlots; ++i)
        {
            auto* o = new DynamicObject();
            if (auto* p = engine.plugins[i].get())
            {
                MemoryBlock m; p->getStateInformation (m);
                o->setProperty ("file", files[i].getFullPathName());
                o->setProperty ("state", m.toBase64Encoding());
            }
            list.add (engine.plugins[i] == nullptr && missing[i].isObject() ? missing[i] : var (o));
        }
        root->setProperty ("plugins", list);
        target.replaceWithText (JSON::toString (var (root)));
    }

    var read (const File& source)
    {
        const var v = JSON::parse (source);
        if (! v.isObject()) return {};
        Array<var> names;
        for (int i = 0; i < kSlots; ++i)
        {
            windows[i].reset();
            const var p = v["plugins"][i];
            const String path = p["file"].toString();
            String name;
            missing[i] = var();
            if (path.isEmpty()) { engine.removePlugin (i); files[i] = File(); }
            else if (engine.loadPlugin (i, File (path)).isEmpty())
            {
                files[i] = File (path);
                MemoryBlock m;
                if (m.fromBase64Encoding (p["state"].toString()))
                    engine.plugins[i]->setStateInformation (m.getData(), (int) m.getSize());
                name = engine.plugins[i]->getName();
            }
            else { engine.removePlugin (i); files[i] = File(); missing[i] = p; name = "MANCA: " + File (path).getFileName(); }
            names.add (name);
        }
        auto* o = new DynamicObject();
        o->setProperty ("ui", v["ui"]); o->setProperty ("plugins", names);
        return var (o);
    }

    void chooseSong (bool saving, const String& ui, Done done)
    {
        engine.stop();
        chooser = std::make_unique<FileChooser> (saving ? "Salva il brano" : "Apri un brano",
                      File::getSpecialLocation (File::userDocumentsDirectory), "*.scaletta");
        const int flags = FileBrowserComponent::canSelectFiles
                            | (saving ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                                      : (int) FileBrowserComponent::openMode);
        chooser->launchAsync (flags, [this, saving, ui, done] (const FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == File()) done (var());
            else if (saving) { write (f.withFileExtension ("scaletta"), ui); done (var (true)); }
            else done (read (f));
        });
    }

    void audioSettings()
    {
        auto* sel = new AudioDeviceSelectorComponent (engine.devices, 0, 32, 2, 2, false, false, false, false);
        sel->setSize (500, 480);
        DialogWindow::LaunchOptions o;
        o.content.setOwned (sel);
        o.dialogTitle = "Scheda audio";
        o.launchAsync();
    }

    void timerCallback() override
    {
        if (engine.playing)
        {
            auto* o = new DynamicObject();
            o->setProperty ("bar", engine.posBar.load()); o->setProperty ("step", engine.posStep.load());
            web->emitEventIfBrowserIsVisible ("pos", var (o));
        }
        if (++ticks % 90 == 0)                          // ricorda la scheda audio scelta
            if (auto xml = engine.devices.createStateXml())
                xml->writeTo (dataDir.getChildFile ("audio.xml"));
    }

    const File dataDir = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Scaletta");
    Engine engine;
    std::unique_ptr<WebBrowserComponent> web;
    std::unique_ptr<PluginWindow> windows[kSlots];
    std::unique_ptr<FileChooser> chooser;
    File files[kSlots];
    var missing[kSlots];                               // plugin non trovati: si conservano nel file
    int ticks = 0;
};

//==============================================================================
class ScalettaApp : public JUCEApplication
{
public:
    const String getApplicationName() override    { return "Scaletta"; }
    const String getApplicationVersion() override { return "0.1.0"; }
    void initialise (const String&) override      { window = std::make_unique<Window>(); }
    void shutdown() override                      { window.reset(); }

    struct Window : DocumentWindow
    {
        Window() : DocumentWindow ("Scaletta", Colour (0xff101216), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (ScalettaApp)
