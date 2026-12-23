// Scaletta 0.1: il motore (audio, MIDI, VST3) sta qui, l'interfaccia in ui/.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <BinaryData.h>
using namespace juce;

static constexpr int kTracks = 8, kSlots = kTracks + 1;   // slot 0 = Maschine, 1..8 = tracce
static constexpr int kSteps = 16;

struct Event { int at, track, note, len, vel; };        // at e len in tick (96 per battuta)
struct Sample { AudioBuffer<float> data; double rate = 48000; };
struct Clip  { std::shared_ptr<Sample> sample; int loopBar = 0; };
struct Bar   { int sec = 0, bar = 0, trigger = -1; std::vector<Event> events; std::vector<Clip> clips; };
struct Route { int slot = -1; MidiOutput* out = nullptr; int channel = 1; int inL = -1, inR = -1; String midiIn; bool thru = true; };
struct Song  { double bpm = 124; std::vector<Bar> loop; Route routes[kTracks]; int selected = 0, trigChannel = 1;
               std::vector<MidiOutput*> clockOuts; double offsetMs = 0; };

//==============================================================================
struct Recording
{
    int track = 0, bars = 1, latency = 0, written = 0, skip = 0;
    double rate = 48000;
    bool stereo = false, hasAudio = false;
    AudioBuffer<float> audio;
    std::vector<Event> notes;                 // at = tick dall'inizio della registrazione
    int open[128];
};

class Engine : public AudioIODeviceCallback, public MidiInputCallback, private AudioPlayHead
{
public:
    Engine()  { formats.addFormat (std::make_unique<VST3PluginFormat>()); }

    AudioDeviceManager devices;
    std::unique_ptr<AudioPluginInstance> plugins[kSlots];
    std::map<String, std::unique_ptr<MidiOutput>> outputs;
    AudioPluginFormatManager formats;
    std::atomic<bool> playing { false }, monitor { false };
    std::atomic<int> posBar { 0 }, posStep { 0 }, countIn { 0 };
    std::atomic<bool> recordingDone { false };
    std::atomic<float> level[kTracks] {};                   // picco dell'ingresso di ogni traccia, per le spie
    std::map<String, int> lastNote;                         // ultima nota arrivata da ogni porta (sotto inLock)

    int noteFrom (const String& id) { const ScopedLock l (inLock); const auto it = lastNote.find (id); return it == lastNote.end() ? -1 : it->second; }
    void inject (int slot, const MidiMessage& m) { const ScopedLock l (lock); injected[slot].addEvent (m, 0); }

    void handleIncomingMidiMessage (MidiInput* source, const MidiMessage& m) override
    {
        if (! (m.isNoteOnOrOff() || m.isController() || m.isPitchWheel() || m.isChannelPressure())) return;
        const ScopedLock l (inLock);
        if (source != nullptr && m.isNoteOn()) lastNote[source->getIdentifier()] = m.getNoteNumber();
        if (source != nullptr && source->getIdentifier() == listenTo) incoming.addEvent (m, 0);
    }

    // Una battuta di conteggio, poi registra MIDI e audio per tutta la parte.
    void record (int track, int bars)
    {
        const ScopedLock l (lock);
        if (song == nullptr || rate <= 0) return;
        auto r = std::make_unique<Recording>();
        r->track = track; r->bars = bars; r->rate = rate;
        r->skip = latencySamples;
        r->hasAudio = song->routes[track].inL >= 0;
        r->stereo = song->routes[track].inR >= 0;
        r->audio.setSize (r->stereo ? 2 : 1, r->hasAudio ? (int) (bars * 4 * 60.0 / song->bpm * rate) : 1);
        r->audio.clear();
        r->notes.reserve (4096);
        std::fill (std::begin (r->open), std::end (r->open), -1);
        rec = std::move (r);
        recordingDone = false;
        tick = -96; sample = 0; startNeeded = true; playing = true;
    }

    std::unique_ptr<Recording> takeRecording()
    {
        const ScopedLock l (lock);
        recordingDone = false;
        return std::move (rec);
    }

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
        {
            const ScopedLock il (inLock);
            listenTo = s->routes[s->selected].midiIn;
        }
        const ScopedLock l (lock);
        song = std::move (s);
    }

    void play()  { const ScopedLock l (lock); tick = 0; sample = 0; voices.clear(); startNeeded = true; playing = true; }
    void stop()
    {
        const ScopedLock l (lock);
        if (! playing.exchange (false)) return;
        stopNeeded = true;
        voices.clear();
        if (! recordingDone) rec.reset();       // stop durante la registrazione: si butta
        countIn = 0;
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
        latencySamples = d->getOutputLatencyInSamples() + d->getInputLatencyInSamples();
        voices.reserve (64);
        for (auto& p : plugins)
            if (p) p->prepareToPlay (rate, d->getCurrentBufferSizeSamples());
        scratch.setSize (64, jmax (4096, d->getCurrentBufferSizeSamples()));
    }

    void audioDeviceStopped() override {}

    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                           int n, const AudioIODeviceCallbackContext&) override
    {
        for (int c = 0; c < numOut; ++c) FloatVectorOperations::clear (out[c], n);
        const ScopedLock l (lock);
        if (song == nullptr) return;

        for (int t = 0; t < kTracks; ++t)
        {
            const auto& r = song->routes[t];
            float peak = 0;
            for (int c : { r.inL, r.inR })
                if (c >= 0 && c < numIn)
                {
                    const auto range = FloatVectorOperations::findMinAndMax (in[c], n);
                    peak = jmax (peak, -range.getStart(), range.getEnd());
                }
            level[t] = jmax (peak, level[t] * 0.9f);
        }

        if (monitor)                                   // ingressi assegnati alle tracce, verso le uscite 1-2
        {
            bool used[64] = {};
            for (const auto& r : song->routes)
            {
                const int pair[2] = { r.inL, r.inR };
                for (int k = 0; k < 2; ++k)
                {
                    const int c = pair[k];
                    if (c < 0 || c >= jmin (64, numIn) || used[c]) continue;
                    used[c] = true;
                    if (r.inR < 0) for (int o = 0; o < jmin (2, numOut); ++o) FloatVectorOperations::add (out[o], in[c], n);
                    else if (k < numOut) FloatVectorOperations::add (out[k], in[c], n);
                }
            }
        }

        MidiBuffer midi[kSlots];
        std::map<MidiOutput*, MidiBuffer> hw;
        for (int i = 0; i < kSlots; ++i) { midi[i].addEvents (injected[i], 0, -1, 0); injected[i].clear(); }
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

        // controller o tastiera della traccia selezionata: suona subito e, se serve, si registra
        {
            MidiBuffer live;
            { const ScopedLock il (inLock); live.swapWith (incoming); }
            const auto& r = song->routes[song->selected];
            for (const auto meta : live)
            {
                auto m = meta.getMessage();
                m.setChannel (r.channel);
                if (r.thru) { if (r.slot >= 0) midi[r.slot].addEvent (m, 0); else if (r.out != nullptr) r.out->sendMessageNow (m); }
                if (rec && ! recordingDone && playing && tick >= -6 && m.isNoteOnOrOff())
                {
                    const int late = (int) std::lround (latencyMs * 0.001 * song->bpm * 24.0 / 60.0);
                    const int t = (int) jmax ((int64) 0, tick - late), note = m.getNoteNumber();
                    auto close = [&] { if (rec->open[note] >= 0) { auto& e = rec->notes[(size_t) rec->open[note]]; e.len = jmax (1, t - e.at); rec->open[note] = -1; } };
                    close();
                    if (m.isNoteOn() && rec->notes.size() < rec->notes.capacity())
                    {
                        rec->open[note] = (int) rec->notes.size();
                        rec->notes.push_back ({ t, rec->track, note, 0, (int) m.getVelocity() });
                    }
                }
            }
        }

        const bool run = playing && ! song->loop.empty() && rate > 0;
        const double samplesPerTick = rate * 60.0 / (song->bpm * 24.0);   // 24 tick per quarto
        blockPpq = tick / 24.0;

        if (run)
        {
                        const int ticksPerBar = 96, ticksPerStep = 6;
            for (; sample < n; sample += samplesPerTick, ++tick)
            {
                const int at = jlimit (0, n - 1, (int) sample);
                if (tick < 0)                              // conteggio: quattro click
                {
                    countIn = (int) (-tick + 23) / 24;
                    if ((-tick) % 24 == 0) { clickPos = 0; clickAt = at; clickHz = tick == -96 ? 1600.0 : 1000.0; }
                    for (auto* o : song->clockOuts) hw[o].addEvent (MidiMessage::midiClock(), at);
                    continue;
                }
                countIn = 0;
                if (tick == 0 && startNeeded) { for (auto* o : song->clockOuts) hw[o].addEvent (MidiMessage::midiStart(), at); startNeeded = false; }
                if (rec && ! recordingDone && tick == rec->bars * 96)
                {
                    for (auto& i : rec->open) if (i >= 0) { auto& e = rec->notes[(size_t) i]; e.len = jmax (1, (int) tick - e.at); i = -1; }
                    if (! rec->hasAudio) recordingDone = true;
                }
                if (rec && tick == 0) recStart = at;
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

                if (inBar % ticksPerStep == 0) { posBar = barIndex; posStep = inBar / ticksPerStep; }
                for (const auto& e : bar.events)
                    if (e.at == inBar)
                    {
                        const auto& r = song->routes[e.track];
                        send (r, MidiMessage::noteOn (r.channel, e.note, (uint8) e.vel), at);
                        pending.push_back ({ r, e.note, tick + jmax (1, e.len - 1) });
                    }
                if (inBar == 0)
                {
                    for (auto& v : voices) v.left = jmin (v.left, at);
                    const double barSeconds = 240.0 / song->bpm;
                    for (const auto& c : bar.clips)
                        if (c.sample && voices.size() < voices.capacity())
                            voices.push_back ({ c.sample, c.loopBar * barSeconds * c.sample->rate, c.sample->rate / rate, at, (int) (barSeconds * rate) + at });
                }
            }
            sample -= n;
        }

        // audio registrato
        for (auto& v : voices)
        {
            const auto& d = v.sample->data;
            const int end = jmin (n, v.left);
            for (int i = v.start; i < end; ++i, v.pos += v.step)
            {
                const int k = (int) v.pos;
                if (k >= d.getNumSamples()) break;
                for (int c = 0; c < jmin (2, numOut); ++c) out[c][i] += d.getSample (jmin (c, d.getNumChannels() - 1), k);
            }
            v.start = 0; v.left -= n;
        }
        voices.erase (std::remove_if (voices.begin(), voices.end(), [] (const Voice& v) { return v.left <= 0; }), voices.end());

        // cattura dell'ingresso, compensando la latenza
        if (rec && rec->hasAudio && ! recordingDone && playing && tick > 0)
        {
            const auto& r = song->routes[rec->track];
            for (int i = jlimit (0, n, recStart); i < n && rec->written < rec->audio.getNumSamples(); ++i)
            {
                if (rec->skip > 0) { --rec->skip; continue; }
                if (r.inL >= 0 && r.inL < numIn) rec->audio.setSample (0, rec->written, in[r.inL][i]);
                if (rec->stereo && r.inR < numIn) rec->audio.setSample (1, rec->written, in[r.inR][i]);
                ++rec->written;
            }
            recStart = 0;
            if (rec->written >= rec->audio.getNumSamples()) recordingDone = true;
        }

        // click del conteggio
        if (clickPos >= 0)
        {
            const int len = (int) (rate * 0.04);
            for (int i = clickAt; i < n && clickPos < len; ++i, ++clickPos)
            {
                const float v = 0.3f * (float) std::sin (MathConstants<double>::twoPi * clickHz * clickPos / rate) * (1.0f - (float) clickPos / len);
                for (int c = 0; c < jmin (2, numOut); ++c) out[c][i] += v;
            }
            clickAt = 0;
            if (clickPos >= len) clickPos = -1;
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
        p.setIsPlaying (playing.load() && tick >= 0);
        return p;
    }

    struct Pending { Route route; int note; int64 offTick; };
    CriticalSection lock, inLock;
    MidiBuffer incoming, injected[kSlots];
    String listenTo;
    std::unique_ptr<Recording> rec;
    struct Voice { std::shared_ptr<Sample> sample; double pos, step; int start, left; };
    std::vector<Voice> voices;
    int latencySamples = 0, recStart = 0, clickPos = -1, clickAt = 0;
    double clickHz = 1000;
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
        engine.devices.addMidiInputDeviceCallback ({}, &engine);
        openMidiInputs();
        takesDir.createDirectory();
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
        engine.devices.removeMidiInputDeviceCallback ({}, &engine);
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
            .withNativeFunction ("midiInputs", [this] (const Array<var>&, Done done)
            {
                openMidiInputs();
                Array<var> list;
                for (auto& d : MidiInput::getAvailableDevices())
                {
                    auto* o = new DynamicObject();
                    o->setProperty ("id", d.identifier); o->setProperty ("name", d.name);
                    list.add (var (o));
                }
                done (list);
            })
            .withNativeFunction ("audioInputs", [this] (const Array<var>&, Done done)
            {
                Array<var> list;                      // solo i canali attivi, nell'ordine in cui arrivano
                if (auto* d = engine.devices.getCurrentAudioDevice())
                {
                    const auto names = d->getInputChannelNames();
                    const auto active = d->getActiveInputChannels();
                    for (int i = 0; i < names.size(); ++i)
                        if (active[i]) list.add (names[i]);
                }
                done (list);
            })
            .withNativeFunction ("test", [this] (const Array<var>& a, Done done)       // (uscita, canale, nota, traccia)
            { done (testNote (a[0].toString(), jlimit (1, 16, (int) a[1]), jlimit (0, 127, (int) a[2]), jlimit (0, kTracks - 1, (int) a[3]))); })
            .withNativeFunction ("status", [this] (const Array<var>&, Done done) { done (status()); })
            .withNativeFunction ("record", [this] (const Array<var>& a, Done done)
            { engine.record (jlimit (0, kTracks - 1, (int) a[0]), jlimit (1, 64, (int) a[1])); done (var()); })
            .withNativeFunction ("trashFiles", [this] (const Array<var>& a, Done done)
            {
                if (auto* list = a[0].getArray())
                    for (auto& v : *list)
                    {
                        const File f (v.toString());
                        if (f.isAChildOf (takesDir)) { cache.erase (f.getFullPathName()); f.moveToTrash(); }
                    }
                done (var());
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

    // Manda una nota di mezzo secondo. Restituisce il motivo se non puo' partire, altrimenti stringa vuota.
    String testNote (const String& dest, int channel, int note, int track)
    {
        const auto on = MidiMessage::noteOn (channel, note, (uint8) 100);
        const auto off = MidiMessage::noteOff (channel, note);
        if (dest.isEmpty()) return "Scegli prima dove mandare le note.";
        if (engine.devices.getCurrentAudioDevice() == nullptr && dest == "vst") return "Nessuna scheda audio aperta.";
        Component::SafePointer<MainComponent> safe (this);
        if (dest == "vst")
        {
            if (engine.plugins[track + 1] == nullptr) return "Nessun VST caricato su questa traccia.";
            engine.inject (track + 1, on);
            Timer::callAfterDelay (500, [safe, off, track] { if (safe != nullptr) safe->engine.inject (track + 1, off); });
            return {};
        }
        auto* o = engine.output (dest);
        if (o == nullptr) return "La porta MIDI non si apre: chiudi gli altri programmi che la usano (Ableton, MIDI Control Center...) e riprova.";
        o->sendMessageNow (on);
        Timer::callAfterDelay (500, [safe, dest, off] { if (safe != nullptr) if (auto* p = safe->engine.output (dest)) p->sendMessageNow (off); });
        return {};
    }

    var status()
    {
        auto* o = new DynamicObject();
        auto* d = engine.devices.getCurrentAudioDevice();
        o->setProperty ("device", d != nullptr ? d->getName() : String());
        Array<var> levels;
        for (auto& l : engine.level) levels.add (l.load());
        o->setProperty ("levels", levels);
        auto* notes = new DynamicObject();
        Array<var> closed;
        for (auto& in : MidiInput::getAvailableDevices())
        {
            const int n = engine.noteFrom (in.identifier);
            if (n >= 0) notes->setProperty (Identifier ("p" + String::toHexString (in.identifier.hashCode64())), var (Array<var> { in.identifier, n }));
            if (! engine.devices.isMidiInputDeviceEnabled (in.identifier)) closed.add (in.identifier);
        }
        Array<var> heard;
        for (auto& p : notes->getProperties()) heard.add (p.value);
        delete notes;
        o->setProperty ("heard", heard);
        o->setProperty ("closedInputs", closed);
        Array<var> failed;
        for (auto& [id, out] : engine.outputs) if (out == nullptr) failed.add (id);
        o->setProperty ("failedOutputs", failed);
        return var (o);
    }

    static int slotOf (const var& v) { return jlimit (0, kSlots - 1, (int) v); }
    File autosaveFile() const { return dataDir.getChildFile ("autosave.scaletta"); }

    void setSong (const var& v)
    {
        auto s = std::make_shared<Song>();
        s->bpm = jlimit (40.0, 220.0, (double) v["bpm"]);
        s->offsetMs = (double) v["offsetMs"];
        s->trigChannel = jlimit (1, 16, (int) v["trigChannel"]);
        s->selected = jlimit (0, kTracks - 1, (int) v["selected"]);
        for (int i = 0; i < kTracks; ++i)
        {
            const var r = v["routes"][i];
            auto& out = s->routes[i];
            out.channel = jlimit (1, 16, (int) r["channel"]);
            const String dest = r["dest"].toString();
            if (dest == "vst") out.slot = i + 1;
            else out.out = engine.output (dest);
            const String input = r["audioIn"].toString();             // "", "2" oppure "2+3"
            if (input.isNotEmpty())
            {
                out.inL = input.upToFirstOccurrenceOf ("+", false, false).getIntValue();
                if (input.containsChar ('+')) out.inR = input.fromFirstOccurrenceOf ("+", false, false).getIntValue();
            }
            out.midiIn = r["midiIn"].toString();
            // se il synth suona se stesso (stessa porta in ingresso e in uscita) non si rimanda indietro la nota
            for (auto& d : MidiInput::getAvailableDevices())
                if (d.identifier == out.midiIn && out.out != nullptr && d.name == out.out->getName()) out.thru = false;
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
                        bar.events.push_back ({ jlimit (0, 95, (int) e[0]), jlimit (0, kTracks - 1, (int) e[1]),
                                                jlimit (0, 127, (int) e[2]), jlimit (1, 96 * 64, (int) e[3]), jlimit (1, 127, (int) e[4]) });
                if (auto* clips = b["clips"].getArray())
                    for (auto& c : *clips)
                        bar.clips.push_back ({ loadSample (c[0].toString()), jmax (0, (int) c[1]) });
                s->loop.push_back (std::move (bar));
            }
        engine.setSong (std::move (s));
    }

    void openMidiInputs()
    {
        for (auto& d : MidiInput::getAvailableDevices())
            if (! engine.devices.isMidiInputDeviceEnabled (d.identifier))
                engine.devices.setMidiInputDeviceEnabled (d.identifier, true);
    }

    std::shared_ptr<Sample> loadSample (const String& path)
    {
        if (auto it = cache.find (path); it != cache.end()) return it->second;
        WavAudioFormat wav;
        const File f (path);
        if (! f.existsAsFile()) return nullptr;
        std::unique_ptr<AudioFormatReader> r (wav.createReaderFor (f.createInputStream().release(), true));
        if (r == nullptr) return nullptr;
        auto s = std::make_shared<Sample>();
        s->rate = r->sampleRate;
        s->data.setSize ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&s->data, 0, (int) r->lengthInSamples, 0, true, true);
        return cache[path] = s;
    }

    // Scrive il file (mai sopra uno esistente) e racconta la take all'interfaccia.
    void finishRecording()
    {
        auto r = engine.takeRecording();
        if (r == nullptr) return;
        auto* o = new DynamicObject();
        o->setProperty ("track", r->track); o->setProperty ("bars", r->bars);
        Array<var> notes, peaks;
        for (auto& e : r->notes) notes.add (Array<var> { e.at, e.note, e.len > 0 ? e.len : jmax (1, r->bars * 96 - e.at), e.vel });
        o->setProperty ("notes", notes);
        if (r->hasAudio)
        {
            const auto file = takesDir.getNonexistentChildFile (Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S")
                                                                + "-traccia" + String (r->track + 1), ".wav");
            WavAudioFormat wav;
            std::unique_ptr<OutputStream> stream = file.createOutputStream();
            std::unique_ptr<AudioFormatWriter> w;
            if (stream != nullptr)
                w = wav.createWriterFor (stream, AudioFormatWriterOptions().withSampleRate (r->rate)
                        .withNumChannels (r->audio.getNumChannels()).withBitsPerSample (24));
            if (w != nullptr && w->writeFromAudioSampleBuffer (r->audio, 0, r->audio.getNumSamples()))
            {
                w.reset();
                o->setProperty ("file", file.getFullPathName()); o->setProperty ("bytes", (int) file.getSize());
                const int step = jmax (1, r->audio.getNumSamples() / 160);
                for (int i = 0; i < 160 && i * step < r->audio.getNumSamples(); ++i)
                    peaks.add (r->audio.getMagnitude (i * step, jmin (step, r->audio.getNumSamples() - i * step)));
            }
            else o->setProperty ("error", "Non riesco a scrivere il file audio.");
        }
        o->setProperty ("peaks", peaks);
        web->emitEventIfBrowserIsVisible ("take", var (o));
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
        // I file di versioni precedenti hanno meno plugin: mai leggere oltre la fine dell'elenco.
        const auto* saved = v["plugins"].getArray();
        // Se l'avvio precedente si è chiuso mentre caricava un plugin, stavolta non si ricarica.
        const auto marker = dataDir.getChildFile ("caricamento-plugin");
        const bool skip = marker.existsAsFile();
        marker.replaceWithText ("1");
        for (int i = 0; i < kSlots; ++i)
        {
            windows[i].reset();
            const var p = saved != nullptr && i < saved->size() ? saved->getReference (i) : var();
            const String path = p["file"].toString();
            String name;
            missing[i] = var();
            if (path.isEmpty()) { engine.removePlugin (i); files[i] = File(); }
            else if (! skip && engine.loadPlugin (i, File (path)).isEmpty())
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
        marker.deleteFile();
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
        if (engine.recordingDone) finishRecording();
        if (engine.playing)
        {
            if (engine.countIn > 0) web->emitEventIfBrowserIsVisible ("count", var (engine.countIn.load()));
            else
            {
            auto* o = new DynamicObject();
            o->setProperty ("bar", engine.posBar.load()); o->setProperty ("step", engine.posStep.load());
            web->emitEventIfBrowserIsVisible ("pos", var (o));
            }
        }
        if (++ticks % 90 == 0)                          // ricorda la scheda audio scelta
            if (auto xml = engine.devices.createStateXml())
                xml->writeTo (dataDir.getChildFile ("audio.xml"));
    }

    const File dataDir = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile ("Scaletta");
    const File takesDir = File::getSpecialLocation (File::userMusicDirectory).getChildFile ("Scaletta").getChildFile ("Registrazioni");
    std::map<String, std::shared_ptr<Sample>> cache;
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
    const String getApplicationVersion() override { return "0.2.1"; }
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
