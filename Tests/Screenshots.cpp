// Renders the pictures of the README and the website, so they can be made again for every release:
//
//   TiniTests --screenshots <output-dir>     (then: python Assets/Screenshots/make_images.py <output-dir>)
//
// Everything in them is made up here (library, presets, a synthetic guitar); nothing of the user's is read.
#include "../Source/PluginProcessor.h"
#include "../Source/UI/MainView.h"

namespace
{
    /** Strummed chords of plucked strings (Karplus-Strong), so the meters and the graphs show something like a guitar. */
    class Guitar
    {
    public:
        float next()
        {
            if (position % 96000 == 0)
                for (size_t s = 0; s < strings.size(); ++s)
                {
                    strings[s].line.assign ((size_t) (48000.0 / frequencies[s]), 0.0f);
                    for (auto& v : strings[s].line)
                        v = random.nextFloat() * 2.0f - 1.0f;
                    strings[s].at = 0;
                    strings[s].wait = (int) s * 700;
                }
            ++position;

            float sum = 0.0f;
            for (auto& string : strings)
            {
                if (--string.wait > 0)
                    continue;
                auto& line = string.line;
                const float v = line[string.at], after = line[(string.at + 1) % line.size()];
                line[string.at] = 0.498f * (v + after);
                string.at = (string.at + 1) % line.size();
                sum += v;
            }
            smooth += 0.35f * (sum - smooth);
            return 0.14f * smooth;
        }

        /** Seconds since the last strum. */
        double sinceStrum() const { return (double) (position % 96000) / 48000.0; }

    private:
        struct String { std::vector<float> line; size_t at = 0; int wait = 0; };
        static constexpr std::array<double, 6> frequencies { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 };
        std::array<String, 6> strings;
        juce::Random random { 7 };
        long position = 0;
        float smooth = 0.0f;
    };

    template <typename T>
    T* findChild (juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* hit = dynamic_cast<T*> (child))
                return hit;
            if (auto* hit = findChild<T> (*child))
                return hit;
        }
        return nullptr;
    }

    struct Model { const char* name; const char* gear; const char* tone; };

    void writeModel (const juce::File& folder, const Model& model)
    {
        const auto source = juce::File (__FILE__).getParentDirectory().getChildFile ("models").getChildFile ("test_wavenet.nam");
        auto json = juce::JSON::parse (source);
        auto* about = json["metadata"].getDynamicObject();
        about->setProperty ("name", model.name);
        about->setProperty ("gear_make", juce::String());
        about->setProperty ("gear_model", model.gear);
        about->setProperty ("tone_type", model.tone);
        folder.getChildFile (juce::String (model.name) + ".nam").replaceWithText (juce::JSON::toString (json));
    }

    void writeCab (const juce::File& folder, const juce::String& name, int seed)
    {
        juce::Random random (seed);
        juce::AudioBuffer<float> ir (1, 9600);
        for (int i = 0; i < ir.getNumSamples(); ++i)
            ir.setSample (0, i, (i == 0 ? 0.8f : 0.3f * (random.nextFloat() * 2.0f - 1.0f)) * std::exp (-(float) i / 400.0f));
        auto out = std::make_unique<juce::FileOutputStream> (folder.getChildFile (name + ".wav"));
        if (std::unique_ptr<juce::AudioFormatWriter> writer { juce::WavAudioFormat().createWriterFor (out.get(), 48000.0, 1, 24, {}, 0) })
        {
            out.release();
            writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
        }
    }
}

void renderScreenshots (const juce::File& dir)
{
    dir.createDirectory();
    const auto work = dir.getChildFile ("made_up_tmp");
    work.deleteRecursively();
    FileLibrary::rootOverride() = work.getChildFile ("library");
    FileLibrary::ensureFolders();

    using Kind = FileLibrary::Kind;
    for (const auto& m : { Model { "Chime Top Boost", "Combo 2x12", "clean" }, { "Blackpanel Clean", "Combo 1x12", "clean" },
                           { "Tweed Breakup", "Combo 1x12", "crunch" }, { "British Plexi", "Head 100 W", "crunch" },
                           { "Hot Rodded Lead", "Head 100 W", "hi_gain" }, { "Modern Rectified", "Head 120 W", "hi_gain" },
                           { "Jazz Solid State", "Combo 2x12", "clean" } })
        writeModel (FileLibrary::libraryFolder (Kind::amps), m);
    for (const auto& m : { Model { "Green Screamer", "Overdrive", "overdrive" }, { "Round Fuzz", "Fuzz", "fx" }, { "Gold Drive", "Overdrive", "overdrive" },
                           { "Orange Distortion", "Distortion", "hi_gain" } })
        writeModel (FileLibrary::libraryFolder (Kind::pedals), m);
    int seed = 1;
    for (const char* name : { "Open Back 1x12", "Open Back 2x12", "Closed Back 4x12", "Closed Back 4x12 Room", "Vintage 4x10" })
        writeCab (FileLibrary::libraryFolder (Kind::cabs), name, seed++);

    TiniAudioProcessor p;
    p.presets.setUserFolder (work.getChildFile ("presets"));
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);

    auto preset = [&p] (const juce::String& name) { p.loadPreset (p.presets.indexOf (name)); };
    for (const auto& [from, name] : { std::pair<const char*, const char*> { "Warm Crunch", "Sunday Blues" }, { "Ambient Wash", "Night Ambience" } })
    {
        preset (from);
        p.saveCurrentAsPreset (name);
    }
    preset ("Warm Crunch");

    std::unique_ptr<juce::AudioProcessorEditor> editor (p.createEditor());
    auto& view = *findChild<MainView> (*editor);
    auto& bar = view.getChain();
    auto wait = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };

    Guitar guitar;
    juce::MidiBuffer midi;
    auto feed = [&] (double ms, const std::function<float()>& source)
    {
        for (double done = 0.0; done < ms; done += 2.0 * 512.0 / 48.0)
        {
            for (int b = 0; b < 2; ++b)
            {
                juce::AudioBuffer<float> buffer (2, 512);
                for (int i = 0; i < 512; ++i)
                {
                    const float v = source();
                    buffer.setSample (0, i, v);
                    buffer.setSample (1, i, v);
                }
                p.processBlock (buffer, midi);
            }
            wait (20);
        }
    };
    auto play = [&] (double ms)   // at least this long, and on until a chord rings
    {
        feed (ms, [&] { return guitar.next(); });
        while (guitar.sinceStrum() < 0.3 || guitar.sinceStrum() > 0.5)
            feed (20, [&] { return guitar.next(); });
    };

    // twice the size of the window: sharp on dense screens
    auto shot = [&] (const char* name)
    {
        const auto file = dir.getChildFile (juce::String (name) + ".png");
        file.deleteFile();
        juce::FileOutputStream out (file);
        juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f), out);
        std::printf ("wrote %s\n", file.getFullPathName().toRawUTF8());
    };

    constexpr int comp = 1, delay = 5, reverb = 6;
    wait (300);

    bar.select (PedalCatalog::ampItem);
    play (2600);
    shot ("amp");

    preset ("Classic Lead");
    wait (100);
    bar.select (PedalCatalog::ampItem);
    play (2600);
    shot ("rig");

    preset ("Ambient Wash");
    wait (100);
    bar.select (delay);
    play (1400);
    shot ("pedal");

    bar.select (comp);
    bar.perform (comp, BlockAction::pin);
    bar.select (reverb);
    play (7000);
    shot ("two");
    bar.perform (comp, BlockAction::pin);

    preset ("Warm Crunch");
    wait (100);
    bar.select (PedalCatalog::ampItem);
    play (600);
    view.togglePalette();
    wait (100);
    view.getPalette()->getSearchBox().setText ("cl");
    play (1200);
    shot ("search");
    view.togglePalette();

    preset ("Sunday Blues");
    findChild<PresetBar> (view)->showList();
    play (900);
    shot ("presets");
    juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
    wait (300);

    bar.getAddButton().triggerClick();
    play (1500);
    shot ("picker");
    bar.getAddButton().triggerClick();
    wait (100);

    view.getFooter().getTunerButton().triggerClick();
    long at = 0;
    feed (1500, [&at]
    {
        const double phase = juce::MathConstants<double>::twoPi * 110.0 * (double) at++ / 48000.0;
        return (float) (0.2 * std::sin (phase) + 0.08 * std::sin (2.0 * phase) + 0.04 * std::sin (3.0 * phase));
    });
    shot ("tuner");
    view.getFooter().getTunerButton().triggerClick();
    wait (100);

    view.showPage (MainView::Page::library);
    auto& list = view.getLibrary().getList();
    view.getLibrary().showSection (Kind::amps);
    wait (300);
    for (int i = 0; i < list.getNumFiles(); ++i)
        list.detailOf (list.getFile (i));
    play (900);
    list.selectFile (FileLibrary::libraryFolder (Kind::amps).getChildFile ("British Plexi.nam"));
    play (1500);
    shot ("library");

    editor.reset();
    work.deleteRecursively();
}
