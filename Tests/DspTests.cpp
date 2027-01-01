// Minimal headless checks for the audio engine. Exit code 0 = all passed.
#include "../Source/DSP/ReverbTail.h"
#include "../Source/PluginProcessor.h"
#include "../Source/LibraryPaths.h"
#include "../Source/DropoutWatch.h"
#include "../Source/DSP/CabResponse.h"
#include "NAM/get_dsp.h"

namespace
{
    int failures = 0;

    void check (bool ok, const juce::String& what)
    {
        std::printf ("[%s] %s\n", ok ? " OK " : "FAIL", what.toRawUTF8());
        if (! ok)
            ++failures;
    }

    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParam (TiniAudioProcessor& p, const juce::String& id, float plainValue)
    {
        auto* param = p.apvts.getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (plainValue));
    }

    /** The processor reads getSampleRate(), which a real host sets before prepareToPlay(). */
    struct Prepared
    {
        Prepared()
        {
            proc.setRateAndBufferSizeDetails (sampleRate, blockSize);
            proc.prepareToPlay (sampleRate, blockSize);
        }
        TiniAudioProcessor proc;
    };

    /** Runs `numBlocks` blocks. `fill` writes the input for each block (block index, buffer). */
    template <typename Fill>
    juce::AudioBuffer<float> run (TiniAudioProcessor& p, int numBlocks, Fill fill)
    {
        juce::AudioBuffer<float> all (2, numBlocks * blockSize);
        juce::MidiBuffer midi;

        for (int b = 0; b < numBlocks; ++b)
        {
            juce::AudioBuffer<float> block (2, blockSize);
            block.clear();
            fill (b, block);
            p.processBlock (block, midi);

            for (int ch = 0; ch < 2; ++ch)
                all.copyFrom (ch, b * blockSize, block, ch, 0, blockSize);
        }
        return all;
    }

    int peakIndex (const juce::AudioBuffer<float>& buf, int channel)
    {
        int best = 0;
        float bestVal = 0.0f;
        for (int i = 0; i < buf.getNumSamples(); ++i)
            if (std::abs (buf.getSample (channel, i)) > bestVal)
            {
                bestVal = std::abs (buf.getSample (channel, i));
                best = i;
            }
        return best;
    }

    float rms (const juce::AudioBuffer<float>& buf, int channel, int from)
    {
        double sum = 0.0;
        for (int i = from; i < buf.getNumSamples(); ++i)
            sum += (double) buf.getSample (channel, i) * buf.getSample (channel, i);
        return (float) std::sqrt (sum / (buf.getNumSamples() - from));
    }

    /** The built-in cabinet colours the sound; a one-sample unit IR makes the cab stage transparent. */
    void useFlatCab (TiniAudioProcessor& p)
    {
        // the built-in cabinet is loaded in the background by the constructor: wait for it first, so
        // that the unit IR is certain to be the last one the engine takes over
        for (int i = 0; i < 300 && p.cabSimulator.getCurrentIRSize() <= 1; ++i)
        {
            run (p, 1, [] (int, juce::AudioBuffer<float>&) {});
            juce::Thread::sleep (10);
        }

        juce::AudioBuffer<float> unit (1, 1);
        unit.setSample (0, 0, 1.0f);
        p.cabSimulator.loadImpulseResponse (std::move (unit), sampleRate, juce::dsp::Convolution::Stereo::no,
                                            juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);

        for (int i = 0; i < 300 && p.cabSimulator.getCurrentIRSize() != 1; ++i)
        {
            run (p, 1, [] (int, juce::AudioBuffer<float>&) {});
            juce::Thread::sleep (10);
        }
        run (p, 8, [] (int, juce::AudioBuffer<float>&) {});   // finish the engine cross-fade
    }

    /** Neutral settings so the signal path is easy to reason about. */
    void makeTransparent (TiniAudioProcessor& p)
    {
        setParam (p, "COMP_ON", 0.0f);
        setParam (p, "OD_ON", 0.0f);
        setParam (p, "DRIVE", 1.0f);
        setParam (p, "MASTER", 10.0f);
        useFlatCab (p);
    }

    /** IR = direct spike + an echo (half amplitude) `delay` samples later. A leading gap would be
        removed by Trim::yes, so the delay has to sit between two non-silent samples. */
    juce::File writeEchoIr (int delay)
    {
        auto irFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("nfa_test_ir.wav");
        irFile.deleteFile();

        juce::WavAudioFormat wav;
        juce::AudioBuffer<float> ir (1, 256);
        ir.clear();
        ir.setSample (0, 0, 1.0f);
        ir.setSample (0, delay, 0.5f);

        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (new juce::FileOutputStream (irFile), sampleRate, 1, 24, {}, 0));
        writer->writeFromAudioSampleBuffer (ir, 0, ir.getNumSamples());
        return irFile;
    }

    /** juce::dsp::Convolution starts with a 1-sample unity IR, so "loaded" means size > 1. */
    bool waitForIr (TiniAudioProcessor& p)
    {
        for (int i = 0; i < 200 && p.cabSimulator.getCurrentIRSize() <= 1; ++i)
        {
            run (p, 1, [] (int, juce::AudioBuffer<float>&) {});
            juce::Thread::sleep (10);
        }
        run (p, 8, [] (int, juce::AudioBuffer<float>&) {});   // finish the engine cross-fade
        return p.cabSimulator.getCurrentIRSize() > 1;
    }

    //==========================================================================
    void testIrIsApplied()
    {
        const int delay = 100;
        auto irFile = writeEchoIr (delay);

        auto impulse = [] (int block, juce::AudioBuffer<float>& buf)
        {
            if (block == 1)
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, 10, 0.05f);   // impulse at absolute sample blockSize + 10
        };

        Prepared prepared;
        auto& p = prepared.proc;
        makeTransparent (p);

        const int at = blockSize + 10;   // where the impulse lands in the output
        auto echoRatio = [&] (const juce::AudioBuffer<float>& out)
        {
            return std::abs (out.getSample (0, at + delay)) / juce::jmax (1.0e-9f, std::abs (out.getSample (0, at)));
        };

        const auto dry = run (p, 6, impulse);
        check (std::abs (peakIndex (dry, 0) - at) < 8, "no IR: impulse passes straight through");
        check (echoRatio (dry) < 0.05f, "no IR: no echo after " + juce::String (delay) + " samples");

        p.loadImpulseResponse (irFile);

        check (waitForIr (p), "IR loaded into convolution engine");

        const auto wet = run (p, 6, impulse);
        check (std::abs (echoRatio (wet) - 0.5f) < 0.15f,
               "IR applied: echo at +" + juce::String (delay) + " samples is ~0.5 of the direct hit (ratio "
               + juce::String (echoRatio (wet), 2) + ")");

        irFile.deleteFile();
    }
    void testBuiltInCab()
    {
        Prepared prepared;
        auto& p = prepared.proc;
        setParam (p, "COMP_ON", 0.0f);
        setParam (p, "OD_ON", 0.0f);
        setParam (p, "DRIVE", 1.0f);
        setParam (p, "MASTER", 10.0f);

        check (p.loadedIrFile == juce::File(), "a new processor has no IR file of its own");
        check (waitForIr (p), "the built-in cabinet is loaded into the convolution engine");

        auto level = [&] (float hz)
        {
            auto out = run (p, 12, [hz] (int block, juce::AudioBuffer<float>& buf)
            {
                for (int i = 0; i < buf.getNumSamples(); ++i)
                {
                    const float v = 0.02f * std::sin (juce::MathConstants<float>::twoPi * hz * (float) (block * blockSize + i) / (float) sampleRate);
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
            });
            return rms (out, 0, 6 * blockSize);
        };

        const float mid = level (500.0f), high = level (8000.0f), low = level (40.0f);
        check (mid > 1.0e-4f, "the built-in cabinet passes the mids (rms " + juce::String (mid, 5) + ")");
        check (high < mid * 0.35f, "the built-in cabinet rolls off 8 kHz (ratio " + juce::String (high / mid, 3) + ")");
        check (low < mid * 0.5f, "the built-in cabinet cuts 40 Hz (ratio " + juce::String (low / mid, 3) + ")");

        // a preset without an IR goes back to the built-in cabinet
        auto irFile = writeEchoIr (100);
        p.loadImpulseResponse (irFile);
        check (p.loadedIrFile == irFile, "a user IR replaces the built-in cabinet");
        p.loadPreset (0);
        check (p.loadedIrFile == juce::File(), "a preset without an IR returns to the built-in cabinet");
        irFile.deleteFile();

        // a session without an IR path does the same
        juce::MemoryBlock saved;
        p.getStateInformation (saved);
        Prepared other;
        auto irFile2 = writeEchoIr (100);
        other.proc.loadImpulseResponse (irFile2);
        other.proc.setStateInformation (saved.getData(), (int) saved.getSize());
        check (other.proc.loadedIrFile == juce::File(), "a session without an IR returns to the built-in cabinet");
        irFile2.deleteFile();
    }
    void testStateRoundTrip()
    {
        const int delay = 100;
        auto irFile = writeEchoIr (delay);

        juce::MemoryBlock saved;
        {
            Prepared a;
            setParam (a.proc, "DRIVE", 77.0f);
            setParam (a.proc, "LOW", 2.0f);
            setParam (a.proc, "COMP_ON", 0.0f);
            setParam (a.proc, "CAB_HIGHCUT", 8000.0f);
            a.proc.loadImpulseResponse (irFile);
            a.proc.getStateInformation (saved);
        }
        check (saved.getSize() > 0, "getStateInformation writes data");

        Prepared b;
        b.proc.setStateInformation (saved.getData(), (int) saved.getSize());

        auto get = [&] (const char* id) { return b.proc.apvts.getRawParameterValue (id)->load(); };
        check (std::abs (get ("DRIVE") - 77.0f) < 0.01f, "state restores DRIVE");
        check (std::abs (get ("LOW") - 2.0f) < 0.01f, "state restores LOW");
        check (get ("COMP_ON") < 0.5f, "state restores the compressor bypass");
        check (std::abs (get ("CAB_HIGHCUT") - 8000.0f) < 1.0f, "state restores CAB_HIGHCUT");
        check (b.proc.loadedIrFile == irFile, "state remembers the IR file");
        check (waitForIr (b.proc), "state reloads the IR into the convolution engine");

        irFile.deleteFile();
    }

    void testEqProcessesBothChannels()
    {
        Prepared prepared;
        auto& p = prepared.proc;
        makeTransparent (p);
        setParam (p, "LOW", 10.0f);   // +15 dB low shelf

        auto sine = [] (int block, juce::AudioBuffer<float>& buf)
        {
            for (int i = 0; i < buf.getNumSamples(); ++i)
            {
                const float v = 0.02f * std::sin (juce::MathConstants<float>::twoPi * 100.0f
                                                  * (float) (block * blockSize + i) / (float) sampleRate);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
        };

        const auto out = run (p, 20, sine);
        const float left = rms (out, 0, 4 * blockSize), right = rms (out, 1, 4 * blockSize);

        check (left > 0.0f && std::abs (left - right) / left < 0.05f,
               "EQ treats both channels equally (L rms " + juce::String (left, 4) + ", R rms " + juce::String (right, 4) + ")");
    }
    void testCompressor()
    {
        auto sine = [] (int block, juce::AudioBuffer<float>& buf)
        {
            for (int i = 0; i < buf.getNumSamples(); ++i)
            {
                const float v = 0.3f * std::sin (juce::MathConstants<float>::twoPi * 220.0f
                                                 * (float) (block * blockSize + i) / (float) sampleRate);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
        };

        auto level = [&] (bool on, float sustain, float mix, float levelDb)
        {
            Prepared prepared;
            auto& p = prepared.proc;
            makeTransparent (p);
            setParam (p, "COMP_ON", on ? 1.0f : 0.0f);
            setParam (p, "COMP_SUST", sustain);
            setParam (p, "COMP_ATT", 1.0f);
            setParam (p, "COMP_MIX", mix);
            setParam (p, "COMP_LVL", levelDb);
            return rms (run (p, 40, sine), 0, 20 * blockSize);
        };

        const float bypassed = level (false, 100.0f, 100.0f, 0.0f);
        const float squashed = level (true, 100.0f, 100.0f, 0.0f);
        check (squashed < bypassed * 0.5f,
               "compressor reduces level of a loud signal (" + juce::String (bypassed, 4) + " -> " + juce::String (squashed, 4) + ")");

        const float boosted = level (true, 100.0f, 100.0f, 12.0f);
        check (std::abs (boosted / squashed - 3.98f) < 0.4f,
               "COMP_LVL +12 dB raises output ~4x (ratio " + juce::String (boosted / squashed, 2) + ")");

        const float dryBlend = level (true, 100.0f, 0.0f, 0.0f);
        check (std::abs (dryBlend / bypassed - 1.0f) < 0.02f,
               "COMP_MIX 0 % leaves the dry signal untouched (ratio " + juce::String (dryBlend / bypassed, 3) + ")");

        const float halfBlend = level (true, 100.0f, 50.0f, 0.0f);
        check (halfBlend > squashed * 1.1f && halfBlend < bypassed * 0.95f,
               "COMP_MIX 50 % lies between compressed and dry");
    }

    //==========================================================================
    auto sineInput (float amplitude, float hz = 220.0f)
    {
        return [=] (int block, juce::AudioBuffer<float>& buf)
        {
            for (int i = 0; i < buf.getNumSamples(); ++i)
            {
                const float v = amplitude * std::sin (juce::MathConstants<float>::twoPi * hz
                                                      * (float) (block * blockSize + i) / (float) sampleRate);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
        };
    }

    /** Output of the whole chain for a sine, after `setup` configured the processor. */
    template <typename Setup>
    juce::AudioBuffer<float> sineThrough (float amplitude, Setup setup, int numBlocks = 40)
    {
        Prepared prepared;
        makeTransparent (prepared.proc);
        setup (prepared.proc);
        return run (prepared.proc, numBlocks, sineInput (amplitude));
    }

    float differenceRms (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from)
    {
        juce::AudioBuffer<float> d (1, a.getNumSamples());
        for (int i = 0; i < a.getNumSamples(); ++i)
            d.setSample (0, i, a.getSample (0, i) - b.getSample (0, i));
        return rms (d, 0, from);
    }

    void addPedal (TiniAudioProcessor& p, const juce::String& id, bool on = true)
    {
        setParam (p, id + "_ADDED", 1.0f);
        setParam (p, id + "_ON", on ? 1.0f : 0.0f);
    }

    void testAddOnPedals()
    {
        const int from = 20 * blockSize;
        const auto ref = sineThrough (0.05f, [] (auto&) {});

        // A pedal that is switched on but was never added to the chain must do nothing.
        {
            const auto out = sineThrough (0.05f, [] (auto& p)
            {
                setParam (p, "DELAY_ON", 1.0f);  setParam (p, "DELAY_MIX", 100.0f);
                setParam (p, "CHORUS_ON", 1.0f); setParam (p, "CHORUS_MIX", 100.0f);
                setParam (p, "REVERB_ON", 1.0f); setParam (p, "REVERB_MIX", 100.0f);
                setParam (p, "BOOST_ON", 1.0f);  setParam (p, "GATE_ON", 1.0f);
            });
            check (differenceRms (out, ref, from) < 1.0e-6f, "pedals that are not in the chain are ignored");
        }

        // An added pedal that is bypassed must do nothing either.
        {
            const auto out = sineThrough (0.05f, [] (auto& p)
            {
                setParam (p, "BOOST_GAIN", 24.0f);
                addPedal (p, "BOOST", false);
                setParam (p, "CHORUS_MIX", 100.0f);
                addPedal (p, "CHORUS", false);
            });
            check (differenceRms (out, ref, from) < 1.0e-6f, "bypassed pedals are ignored");
        }

        // Boost
        {
            const auto quiet = rms (sineThrough (0.01f, [] (auto&) {}), 0, from);
            const auto loud = rms (sineThrough (0.01f, [] (auto& p) { setParam (p, "BOOST_GAIN", 12.0f); addPedal (p, "BOOST"); }), 0, from);
            check (std::abs (loud / quiet - 3.98f) < 0.4f, "boost +12 dB raises level ~4x (ratio " + juce::String (loud / quiet, 2) + ")");
        }

        // Noise gate: mutes a signal far below the threshold, lets a loud one through.
        {
            auto gated = [] (auto& p) { setParam (p, "GATE_THRESH", -40.0f); addPedal (p, "GATE"); };

            const auto hissOff = rms (sineThrough (0.0005f, [] (auto&) {}), 0, from);
            const auto hissOn = rms (sineThrough (0.0005f, gated), 0, from);
            check (hissOn < hissOff * 0.2f, "gate mutes a signal below the threshold (" + juce::String (hissOff, 6) + " -> " + juce::String (hissOn, 6) + ")");

            const auto loudOff = rms (sineThrough (0.2f, [] (auto&) {}), 0, from);
            const auto loudOn = rms (sineThrough (0.2f, gated), 0, from);
            check (std::abs (loudOn / loudOff - 1.0f) < 0.1f, "gate passes a signal above the threshold (ratio " + juce::String (loudOn / loudOff, 3) + ")");
        }

        // Chorus changes the waveform
        {
            const auto out = sineThrough (0.05f, [] (auto& p) { setParam (p, "CHORUS_MIX", 100.0f); addPedal (p, "CHORUS"); });
            check (differenceRms (out, ref, from) > 0.2f * rms (ref, 0, from), "chorus modulates the signal");
        }

        // Delay: an echo of the right size at the right time
        {
            Prepared prepared;
            auto& p = prepared.proc;
            makeTransparent (p);
            setParam (p, "DELAY_TIME", 100.0f);
            setParam (p, "DELAY_FB", 0.0f);
            setParam (p, "DELAY_MIX", 50.0f);
            addPedal (p, "DELAY");

            run (p, 12, [] (int, juce::AudioBuffer<float>&) {});   // let the time smoothing settle

            const auto out = run (p, 20, [] (int block, juce::AudioBuffer<float>& buf)
            {
                if (block == 1)
                    for (int ch = 0; ch < 2; ++ch)
                        buf.setSample (ch, 10, 0.05f);
            });

            const int at = blockSize + 10, echoAt = at + 4800;
            float echo = 0.0f;
            for (int i = echoAt - 3; i <= echoAt + 3; ++i)
                echo = juce::jmax (echo, std::abs (out.getSample (0, i)));

            const float ratio = echo / std::abs (out.getSample (0, at));
            check (std::abs (ratio - 0.5f) < 0.1f, "delay: echo arrives after 100 ms at the mix level (ratio " + juce::String (ratio, 2) + ")");
        }

        // Reverb leaves a tail; with the mix at 0 it is transparent
        {
            auto tailEnergy = [&] (float mix)
            {
                Prepared prepared;
                auto& p = prepared.proc;
                makeTransparent (p);
                setParam (p, "REVERB_SIZE", 80.0f);
                setParam (p, "REVERB_MIX", mix);
                addPedal (p, "REVERB");

                const auto out = run (p, 20, [] (int block, juce::AudioBuffer<float>& buf)
                {
                    if (block == 1)
                        for (int ch = 0; ch < 2; ++ch)
                            buf.setSample (ch, 10, 0.05f);
                });

                double sum = 0.0;
                for (int i = 4000; i < out.getNumSamples(); ++i)
                    sum += std::abs (out.getSample (0, i));
                return (float) sum;
            };

            const float dry = tailEnergy (0.0f), wet = tailEnergy (100.0f);
            check (wet > 50.0f * juce::jmax (dry, 1.0e-6f), "reverb leaves a tail (" + juce::String (dry, 5) + " -> " + juce::String (wet, 3) + ")");

            const auto out = sineThrough (0.05f, [] (auto& p) { setParam (p, "REVERB_MIX", 0.0f); addPedal (p, "REVERB"); });
            check (std::abs (rms (out, 0, from) / rms (ref, 0, from) - 1.0f) < 0.03f, "reverb mix 0 % is transparent");
        }
    }

    //==========================================================================
    void testChainOrder()
    {
        const int from = 20 * blockSize;
        auto order = PedalCatalog::defaultOrder();

        check (PedalCatalog::isValidOrder (order), "the default chain order is a valid permutation");
        check (order[5] == PedalCatalog::ampItem, "the amp starts between the pre-amp and post-amp pedals (the parked Capture pedal sits just before it)");

        // Same pedals, different order: a boost ahead of the overdrive gets squashed by it, a boost
        // behind the overdrive is plain gain.
        auto boostThenOverdrive = [] (auto& p)
        {
            setParam (p, "OD_ON", 1.0f);
            addPedal (p, "BOOST");
            setParam (p, "BOOST_GAIN", 24.0f);
        };

        const auto before = sineThrough (0.05f, boostThenOverdrive);

        auto swapped = order;
        std::swap (swapped[2], swapped[3]);   // boost <-> overdrive
        const auto after = sineThrough (0.05f, [&] (auto& p) { boostThenOverdrive (p); p.setChainOrder (swapped); });

        const float ratio = rms (after, 0, from) / rms (before, 0, from);
        check (ratio > 1.1f, "moving the boost behind the overdrive changes the sound (level x" + juce::String (ratio, 2) + ")");

        // The cab is a block of its own: an overdrive sounds different in front of it and behind it.
        {
            auto move = [&] (bool behind)
            {
                std::vector<int> items (order.begin(), order.end());
                items.erase (std::find (items.begin(), items.end(), 3));
                items.insert (std::find (items.begin(), items.end(), PedalCatalog::cabItem) + (behind ? 1 : 0), 3);
                PedalCatalog::ChainOrder moved {};
                std::copy (items.begin(), items.end(), moved.begin());
                return sineThrough (0.5f, [&] (auto& p) { addPedal (p, "OD"); setParam (p, "OD_ON", 1.0f); setParam (p, "OD_GAIN", 10.0f); setParam (p, "CAB_HIGHCUT", 4000.0f); p.setChainOrder (moved); });
            };
            const auto inFront = move (false), behind = move (true);
            const float change = differenceRms (inFront, behind, from) / rms (behind, 0, from);
            check (change > 0.01f, "the cab works where it stands in the chain (change " + juce::String (change, 3) + ")");
        }

        // Orders from before that (34 items, the cab inside the amp) get the cab right behind the amp: the same sound.
        {
            auto moved = order;
            std::swap (moved[0], moved[5]);   // the amp first
            juce::StringArray text;
            for (int item : moved)
                if (! PedalCatalog::isCab (item))
                    text.add (juce::String (item));
            PedalCatalog::ChainOrder migrated {};
            check (text.size() == 34 && PedalCatalog::orderFromString (text.joinIntoString (","), migrated)
                       && migrated[0] == PedalCatalog::ampItem && migrated[1] == PedalCatalog::cabItem && PedalCatalog::isValidOrder (migrated),
                   "an order from before the cab was a block puts it right behind the amp");
            text.set (3, text[4]);
            check (! PedalCatalog::orderFromString (text.joinIntoString (","), migrated), "...and a broken one is still refused");
        }

        // Garbage orders are rejected and leave the chain as it was.
        {
            Prepared p;
            auto bad = order;
            bad[0] = bad[1];
            p.proc.setChainOrder (bad);
            check (p.proc.getChainOrder() == order, "an invalid chain order is ignored");
        }

        // The order is part of the saved state.
        {
            juce::MemoryBlock saved;
            {
                Prepared a;
                a.proc.setChainOrder (swapped);
                a.proc.getStateInformation (saved);
            }
            Prepared b;
            b.proc.setStateInformation (saved.getData(), (int) saved.getSize());
            check (b.proc.getChainOrder() == swapped, "state restores the chain order");
        }
    }

    //==========================================================================
    void testNamCoreIsLinked()
    {
        std::printf ("\n-- NAM core --\n");

        bool threw = false;
        try
        {
            auto model = nam::get_dsp (std::filesystem::path ("this_model_does_not_exist.nam"));
        }
        catch (const std::exception&)
        {
            threw = true;
        }
        check (threw, "the NAM core is linked and refuses a missing model file");
    }

    //==========================================================================
    juce::File testModel()
    {
        return juce::File (__FILE__).getParentDirectory().getChildFile ("models").getChildFile ("test_wavenet.nam");
    }

    /** Loads happen on a background thread; the audio thread picks the model up in its next block. */
    bool waitForNam (TiniAudioProcessor& p)
    {
        for (int i = 0; i < 500; ++i)
        {
            const auto state = p.nam.getStatus().state;
            if (state == NamEngine::Status::State::ready || state == NamEngine::Status::State::failed)
                break;
            juce::Thread::sleep (10);
        }
        run (p, 2, [] (int, juce::AudioBuffer<float>&) {});
        return p.nam.getStatus().state == NamEngine::Status::State::ready;
    }

    bool allFinite (const juce::AudioBuffer<float>& b)
    {
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                if (! std::isfinite (b.getSample (ch, i)))
                    return false;
        return true;
    }

    void testNamModel()
    {
        std::printf ("\n-- NAM model --\n");
        const int from = 20 * blockSize;
        const auto model = testModel();
        check (model.existsAsFile(), "the test model file is there");

        const auto builtIn = sineThrough (0.1f, [] (auto&) {});

        // Picking NAM without a model keeps the built-in amp.
        {
            const auto out = sineThrough (0.1f, [] (auto& p) { setParam (p, "AMP_TYPE", 1.0f); });
            check (differenceRms (out, builtIn, from) < 1.0e-6f, "AMP_TYPE = NAM without a model falls back to the built-in amp");
        }

        // With a model the sound changes and stays sane.
        {
            bool loaded = false;
            const auto namOut = sineThrough (0.1f, [&] (auto& p)
            {
                setParam (p, "AMP_TYPE", 1.0f);
                p.loadNamModel (model);
                loaded = waitForNam (p);

                const auto info = p.nam.getModelInfo();
                check (info.name == "test_wavenet" && info.hasLoudness && info.trainingRate > 0.0,
                       "model info is read: " + info.name + ", " + juce::String (info.trainingRate) + " Hz, "
                           + juce::String (info.loudnessDb, 1) + " dB");
                check (! info.resampled, "no resampling at the training rate");
            });
            check (loaded, "the model loads in the background");
            check (allFinite (namOut) && rms (namOut, 0, from) > 1.0e-4f, "the model produces a finite, audible signal");
            check (differenceRms (namOut, builtIn, from) > 0.1f * rms (builtIn, 0, from), "the model sounds different from the built-in amp");
        }

        // The output trim and normalisation work.
        {
            auto withOut = [&] (float db, bool normalise)
            {
                return rms (sineThrough (0.1f, [&] (auto& p)
                {
                    setParam (p, "AMP_TYPE", 1.0f);
                    setParam (p, "NAM_OUT", db);
                    setParam (p, "NAM_NORM", normalise ? 1.0f : 0.0f);
                    p.loadNamModel (model);
                    waitForNam (p);
                }), 0, from);
            };

            const float plain = withOut (0.0f, false), louder = withOut (6.0f, false);
            check (std::abs (louder / plain - 2.0f) < 0.1f, "NAM output +6 dB doubles the level (ratio " + juce::String (louder / plain, 2) + ")");

            const float normalised = withOut (0.0f, true);
            const float expected = juce::Decibels::decibelsToGain ((float) (NamEngine::targetLoudnessDb + 20.020729));
            check (std::abs (normalised / plain - expected) < 0.05f * expected, "normalising levels the model to -18 dB loudness");
        }

        // A broken file reports an error and does not disturb the sound.
        {
            auto bad = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("nfa_broken.nam");
            bad.replaceWithText ("this is not a model");

            Prepared prepared;
            auto& p = prepared.proc;
            setParam (p, "AMP_TYPE", 1.0f);
            p.loadNamModel (bad);
            const bool ready = waitForNam (p);
            check (! ready && p.nam.getStatus().state == NamEngine::Status::State::failed && p.nam.getStatus().message.isNotEmpty(),
                   "a broken model file is reported as failed: " + p.nam.getStatus().message);
            check (! p.nam.hasModel(), "...and no model is active");
            bad.deleteFile();
        }

        // Unloading goes back to the built-in amp.
        {
            const auto out = sineThrough (0.1f, [&] (auto& p)
            {
                setParam (p, "AMP_TYPE", 1.0f);
                p.loadNamModel (model);
                waitForNam (p);
                p.unloadNamModel();
                run (p, 2, [] (int, juce::AudioBuffer<float>&) {});
            });
            // (a tiny difference is left over from the model's last blocks decaying in the filters)
            check (differenceRms (out, builtIn, from) < 0.002f * rms (builtIn, 0, from), "unloading the model returns to the built-in amp");
        }

        // Another host rate: the model is resampled, blocks larger than prepared are fine.
        {
            TiniAudioProcessor p;
            p.setRateAndBufferSizeDetails (44100.0, 256);
            p.prepareToPlay (44100.0, 256);
            setParam (p, "AMP_TYPE", 1.0f);
            p.loadNamModel (model);
            const bool loaded = waitForNam (p);

            check (loaded && p.nam.getModelInfo().resampled && p.nam.getLatencySamples() > 0, "at 44.1 kHz the model is resampled");

            juce::AudioBuffer<float> big (2, 1000);   // larger than the 256 samples prepared
            juce::MidiBuffer midi;
            bool finite = true;
            for (int b = 0; b < 20; ++b)
            {
                for (int i = 0; i < big.getNumSamples(); ++i)
                    for (int ch = 0; ch < 2; ++ch)
                        big.setSample (ch, i, 0.1f * std::sin (0.03f * (float) (b * 1000 + i)));
                p.processBlock (big, midi);
                finite = finite && allFinite (big);
            }
            check (finite && big.getMagnitude (0, 1000) > 1.0e-4f, "resampled output is finite and audible, also for oversized blocks");
        }

        // A change of host rate reloads the model for the new rate.
        {
            TiniAudioProcessor p;
            p.setRateAndBufferSizeDetails (48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            setParam (p, "AMP_TYPE", 1.0f);
            p.loadNamModel (model);
            waitForNam (p);
            check (! p.nam.getModelInfo().resampled, "model prepared at 48 kHz is not resampled");

            p.setRateAndBufferSizeDetails (96000.0, 512);
            p.prepareToPlay (96000.0, 512);
            check (waitForNam (p) && p.nam.getModelInfo().resampled, "preparing at 96 kHz reloads the model with resampling");
        }

        // The model is part of the saved state and of user presets.
        {
            juce::MemoryBlock saved;
            {
                Prepared a;
                a.proc.loadNamModel (model);
                waitForNam (a.proc);
                a.proc.getStateInformation (saved);
            }
            Prepared b;
            b.proc.setStateInformation (saved.getData(), (int) saved.getSize());
            check (waitForNam (b.proc) && b.proc.nam.getFile() == model, "state restores the NAM model");
        }
        {
            auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("nfa_nam_preset_test");
            folder.deleteRecursively();

            Prepared a;
            a.proc.presets.setUserFolder (folder);
            a.proc.loadNamModel (model);
            waitForNam (a.proc);
            const int index = a.proc.saveCurrentAsPreset ("With Model");

            Prepared b;
            b.proc.presets.setUserFolder (folder);
            const int found = b.proc.presets.indexOf ("With Model");
            check (index >= 0 && found >= 0 && b.proc.presets.get (found).namPath == model.getFullPathName(), "a user preset stores the NAM model path");

            b.proc.loadPreset (found);
            check (waitForNam (b.proc) && b.proc.nam.getFile() == model, "loading that preset loads the model");
            folder.deleteRecursively();
        }
    }

    //==========================================================================
    void testNamA2()
    {
        std::printf ("\n-- NAM A2 --\n");
        const int from = 20 * blockSize;
        const auto a2 = juce::File (__FILE__).getParentDirectory().getChildFile ("models").getChildFile ("test_a2.nam");
        check (a2.existsAsFile(), "the A2 test model file is there");

        // An A2 file (a slimmable container with a Lite and a Full network) loads and sounds sane.
        juce::AudioBuffer<float> out;
        {
            bool loaded = false;
            out = sineThrough (0.1f, [&] (auto& p)
            {
                setParam (p, "AMP_TYPE", 1.0f);
                p.loadNamModel (a2);
                loaded = waitForNam (p);

                const auto info = p.nam.getModelInfo();
                check (info.trainingRate == 48000.0 && info.hasLoudness && ! info.resampled,
                       "A2 model info is read (" + info.name + ", " + juce::String (info.loudnessDb, 1) + " dB)");
            });
            check (loaded, "an A2 model loads");
            check (allFinite (out) && rms (out, 0, from) > 1.0e-4f, "an A2 model produces a finite, audible signal");
        }

        // A2 runs at another host rate too.
        {
            TiniAudioProcessor p;
            p.setRateAndBufferSizeDetails (44100.0, 512);
            p.prepareToPlay (44100.0, 512);
            setParam (p, "AMP_TYPE", 1.0f);
            p.loadNamModel (a2);
            check (waitForNam (p) && p.nam.getModelInfo().resampled, "an A2 model is resampled at 44.1 kHz");
        }

        // How much of the real-time budget a block takes. Machine dependent: only a loose limit is
        // enforced, the numbers are printed.
        {
            auto budgetUsed = [&] (const juce::File& model)
            {
                Prepared prepared;
                auto& p = prepared.proc;
                setParam (p, "AMP_TYPE", 1.0f);
                p.loadNamModel (model);
                waitForNam (p);

                const int blocks = 300;
                run (p, 20, sineInput (0.1f));   // warm up
                const double start = juce::Time::getMillisecondCounterHiRes();
                run (p, blocks, sineInput (0.1f));
                const double ms = juce::Time::getMillisecondCounterHiRes() - start;
                return ms / (1000.0 * blocks * blockSize / sampleRate);
            };

            const double a2Used = budgetUsed (a2), a1Used = budgetUsed (testModel());
            std::printf ("    whole plugin, NAM amp, 512 samples @ 48 kHz: A2 %.1f %%, small A1 example %.1f %% of real time\n",
                         a2Used * 100.0, a1Used * 100.0);
            check (a2Used < 0.5, "an A2 model uses less than half of the real-time budget");
        }
    }

    //==========================================================================
    void testPedalCopies()
    {
        std::printf ("\n-- pedal copies --\n");
        const int from = 20 * blockSize;

        // Copy 0 keeps the old parameter ids; the first compressor and overdrive start in the chain.
        {
            Prepared p;
            check (p.proc.apvts.getRawParameterValue ("COMP_ADDED")->load() > 0.5f && p.proc.apvts.getRawParameterValue ("COMP_ADDED_2")->load() < 0.5f,
                   "a new chain has one compressor");
            check (p.proc.apvts.getParameter ("DELAY_TIME") != nullptr && p.proc.apvts.getParameter ("DELAY_TIME_3") != nullptr,
                   "copy 0 keeps the plain parameter ids, copies get a suffix");
            check (PedalCatalog::addedId (PedalCatalog::makeItem (1, 0)) == "COMP_ADDED"
                       && PedalCatalog::addedId (PedalCatalog::makeItem (1, 1)) == "COMP_ADDED_2"
                       && PedalCatalog::addedId (PedalCatalog::makeItem (5, 0)) == "DELAY_ADDED",
                   "added ids are derived consistently");
        }

        // Two boosts in a row stack their gain.
        {
            auto boosts = [] (int n)
            {
                return [n] (auto& p)
                {
                    for (int copy = 0; copy < n; ++copy)
                    {
                        const auto sfx = copy == 0 ? juce::String() : "_" + juce::String (copy + 1);
                        setParam (p, "BOOST_GAIN" + sfx, 12.0f);
                        setParam (p, "BOOST_ADDED" + sfx, 1.0f);
                        setParam (p, "BOOST_ON" + sfx, 1.0f);
                    }
                };
            };

            const auto one = rms (sineThrough (0.01f, boosts (1)), 0, from);
            const auto two = rms (sineThrough (0.01f, boosts (2)), 0, from);
            check (std::abs (two / one - 3.98f) < 0.5f, "a second boost copy adds its gain (ratio " + juce::String (two / one, 2) + ")");
        }

        // A copy that is parked (not added) or bypassed does nothing, even with extreme settings.
        {
            const auto ref = sineThrough (0.05f, [] (auto&) {});
            const auto out = sineThrough (0.05f, [] (auto& p)
            {
                setParam (p, "BOOST_GAIN_2", 24.0f);
                setParam (p, "BOOST_ON_2", 1.0f);
                setParam (p, "DELAY_MIX_3", 100.0f);
                setParam (p, "DELAY_ADDED_3", 1.0f);
                setParam (p, "DELAY_ON_3", 0.0f);
            });
            check (differenceRms (out, ref, from) < 1.0e-6f, "copies that are not in the chain or are bypassed are ignored");
        }

        // The chain order round-trips through its text form and rejects garbage.
        {
            auto order = PedalCatalog::defaultOrder();
            std::swap (order[0], order[9]);
            PedalCatalog::ChainOrder parsed {};
            check (PedalCatalog::orderFromString (PedalCatalog::orderToString (order), parsed) && parsed == order,
                   "chain order survives orderToString / orderFromString");
            check (! PedalCatalog::orderFromString ("1,2,3", parsed) && parsed == order, "a chain order of the wrong size is rejected");
        }

        // Version 1 sessions and presets stored 8 items packed into an integer: they must still load.
        {
            // old default: gate comp boost od AMP(7) chorus delay reverb
            const int legacyItems[] = { 0, 1, 2, 3, 7, 4, 5, 6 };
            juce::uint32 packed = 0;
            for (int i = 0; i < 8; ++i)
                packed |= (juce::uint32) legacyItems[i] << (4 * i);

            PedalCatalog::ChainOrder converted {};
            check (PedalCatalog::orderFromLegacy (packed, converted) && converted == PedalCatalog::defaultOrder(),
                   "a version 1 chain order converts to the new default order");

            // an old session
            Prepared a;
            juce::MemoryBlock current;
            a.proc.getStateInformation (current);
            auto xml = juce::AudioProcessor::getXmlFromBinary (current.getData(), (int) current.getSize());
            auto state = juce::ValueTree::fromXml (*xml);
            state.removeProperty ("chain", nullptr);
            state.setProperty ("chainOrder", (int) packed, nullptr);

            juce::MemoryBlock old;
            juce::AudioProcessor::copyXmlToBinary (*state.createXml(), old);

            Prepared b;
            auto swapped = PedalCatalog::defaultOrder();
            std::swap (swapped[0], swapped[1]);
            b.proc.setChainOrder (swapped);
            b.proc.setStateInformation (old.getData(), (int) old.getSize());
            check (b.proc.getChainOrder() == PedalCatalog::defaultOrder(), "a version 1 session restores its chain order");

            // an old preset file
            auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("nfa_legacy_preset_test");
            folder.deleteRecursively();
            folder.createDirectory();

            juce::XmlElement preset ("NeuralFlowPreset");
            preset.setAttribute ("version", 1);
            preset.setAttribute ("name", "Old Preset");
            preset.setAttribute ("chainOrder", (int) packed);
            check (preset.writeTo (folder.getChildFile ("Old Preset" + juce::String (PresetManager::fileExtension))), "wrote a version 1 preset file");

            PresetManager manager (folder);
            const int index = manager.indexOf ("Old Preset");
            check (index >= 0 && manager.get (index).order == PedalCatalog::defaultOrder(), "a version 1 preset file keeps its chain order");
            folder.deleteRecursively();
        }
    }

    //==========================================================================
    void testPresets()
    {
        std::printf ("\n-- presets --\n");

        auto tempFolder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("nfa_preset_test_" + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));

        {
            Prepared a;
            auto& p = a.proc;
            p.presets.setUserFolder (tempFolder);

            const int numFactory = p.presets.getNumFactory();
            check (numFactory >= 5, "there are factory presets (" + juce::String (numFactory) + ")");
            check (p.getNumPrograms() == numFactory, "the host sees the factory presets as programs");

            // every factory preset only names real parameters, in range, with a valid chain order
            bool idsOk = true, orderOk = true, namesOk = true;
            for (int i = 0; i < numFactory; ++i)
            {
                const auto& preset = p.presets.get (i);
                orderOk = orderOk && PedalCatalog::isValidOrder (preset.order);
                namesOk = namesOk && preset.name.isNotEmpty() && p.presets.indexOf (preset.name) == i;
                for (const auto& [id, v] : preset.values)
                {
                    auto* r = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id));
                    idsOk = idsOk && r != nullptr && v >= r->getNormalisableRange().start && v <= r->getNormalisableRange().end;
                }
            }
            check (idsOk, "factory presets only use existing parameters inside their range");
            check (orderOk, "factory presets have valid chain orders");
            check (namesOk, "factory preset names are unique");

            // every factory preset makes sound without blowing up
            bool allFinite = true, allAudible = true;
            for (int i = 0; i < numFactory; ++i)
            {
                p.loadPreset (i);
                auto out = run (p, 40, [] (int b, juce::AudioBuffer<float>& buf)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int n = 0; n < buf.getNumSamples(); ++n)
                            buf.setSample (ch, n, 0.2f * std::sin (juce::MathConstants<float>::twoPi * 196.0f * (float) (b * blockSize + n) / (float) sampleRate));
                });
                for (int n = 0; n < out.getNumSamples(); ++n)
                    allFinite = allFinite && std::isfinite (out.getSample (0, n)) && std::abs (out.getSample (0, n)) < 8.0f;
                allAudible = allAudible && out.getMagnitude (0, 0, out.getNumSamples()) > 0.01f;
            }
            check (allFinite, "every factory preset produces finite, bounded audio");
            check (allAudible, "every factory preset is audible");

            // loading applies parameters, which pedals are in the chain, and their order
            const int hg = p.presets.indexOf ("High Gain Rhythm");
            check (hg >= 0 && p.loadPreset (hg), "a factory preset loads");
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 85.0f) < 0.01f, "preset sets the amp drive");
            check (p.apvts.getRawParameterValue ("GATE_ADDED")->load() > 0.5f, "preset puts its pedals in the chain");
            check (p.apvts.getRawParameterValue ("CHORUS_ADDED")->load() < 0.5f, "preset leaves the other pedals out");
            check (p.getCurrentPresetIndex() == hg && ! p.isPresetModified(), "the loaded preset is current and unmodified");

            // changing a knob marks it as edited; loading another preset replaces everything
            setParam (p, "DRIVE", 20.0f);
            check (p.isPresetModified(), "a tweak marks the preset as edited");
            auto swappedOrder = p.getChainOrder();
            std::swap (swappedOrder[0], swappedOrder[1]);
            p.setChainOrder (swappedOrder);
            p.loadPreset (p.presets.indexOf ("Default"));
            check (p.getChainOrder() == PedalCatalog::defaultOrder(), "loading Default restores the chain order");
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 50.0f) < 0.01f
                       && p.apvts.getRawParameterValue ("GATE_ADDED")->load() < 0.5f,
                   "loading Default resets the settings and removes extra pedals");

            // name rules
            check (p.presets.validateName ("").failed(), "an empty name is rejected");
            check (p.presets.validateName ("  ").failed(), "a blank name is rejected");
            check (p.presets.validateName ("classic LEAD").failed(), "a factory name cannot be reused");
            check (p.presets.validateName ("a/b").failed(), "a name with path characters is rejected");
            check (p.presets.validateName (juce::String::repeatedString ("x", 60)).failed(), "an over-long name is rejected");
            check (p.saveCurrentAsPreset ("Default") < 0, "saving over a factory preset is refused");

            // save, edit, reload
            p.loadPreset (hg);
            setParam (p, "DRIVE", 33.0f);
            setParam (p, "REVERB_ADDED", 1.0f);
            setParam (p, "REVERB_MIX", 61.0f);
            auto order = p.getChainOrder();
            std::swap (order[0], order[2]);
            p.setChainOrder (order);

            const int saved = p.saveCurrentAsPreset ("  My Test Tone ");
            check (saved >= numFactory, "saving creates a user preset");
            check (saved >= 0 && p.presets.get (saved).name == "My Test Tone" && ! p.presets.get (saved).factory,
                   "the name is trimmed and the preset is a user preset");
            check (p.getCurrentPresetIndex() == saved && ! p.isPresetModified(), "after saving, the new preset is current and unmodified");
            check (tempFolder.getNumberOfChildFiles (juce::File::findFiles, "*.nfpreset") == 1, "a preset file was written");

            p.loadPreset (p.presets.indexOf ("Default"));
            check (p.loadPreset (saved), "a user preset loads");
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 33.0f) < 0.01f
                       && std::abs (p.apvts.getRawParameterValue ("REVERB_MIX")->load() - 61.0f) < 0.01f
                       && p.apvts.getRawParameterValue ("REVERB_ADDED")->load() > 0.5f,
                   "loading a user preset restores the saved knobs and pedals");
            check (p.getChainOrder() == order, "loading a user preset restores the chain order");

            // saving under the same name replaces, it does not add
            setParam (p, "DRIVE", 44.0f);
            check (p.presets.wouldOverwrite ("my test tone"), "an existing user name is reported as an overwrite");
            const int again = p.saveCurrentAsPreset ("My Test Tone");
            check (again == saved && p.presets.size() == numFactory + 1, "saving under the same name replaces the preset");
            p.loadPreset (p.presets.indexOf ("Default"));
            p.loadPreset (again);
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 44.0f) < 0.01f, "the replaced preset holds the new values");

            // user presets are listed after the factory ones, alphabetically
            p.saveCurrentAsPreset ("Aardvark");
            check (p.presets.get (numFactory).name == "Aardvark" && p.presets.get (numFactory + 1).name == "My Test Tone",
                   "user presets are sorted after the factory presets");

            // the preset the session was based on survives a save / restore of the plugin state
            p.loadPreset (p.presets.indexOf ("My Test Tone"));
            juce::MemoryBlock state;
            p.getStateInformation (state);

            Prepared b;
            b.proc.presets.setUserFolder (tempFolder);
            b.proc.setStateInformation (state.getData(), (int) state.getSize());
            check (b.proc.getCurrentPresetIndex() == b.proc.presets.indexOf ("My Test Tone") && ! b.proc.isPresetModified(),
                   "the session remembers which preset it is on");

            // a host echoing the current program must not wipe the restored settings
            setParam (b.proc, "DRIVE", 12.0f);
            b.proc.setCurrentProgram (b.proc.getCurrentProgram());
            check (std::abs (b.proc.apvts.getRawParameterValue ("DRIVE")->load() - 12.0f) < 0.01f,
                   "re-selecting the current host program does not reload it");

            const int other = (b.proc.getCurrentProgram() + 1) % numFactory;
            b.proc.setCurrentProgram (other);
            check (b.proc.getCurrentProgram() == other && b.proc.getCurrentPresetIndex() == other,
                   "the host can switch programs");
        }

        // a fresh manager finds the saved files
        {
            PresetManager fresh (tempFolder);
            check (fresh.size() == fresh.getNumFactory() + 2 && fresh.indexOf ("My Test Tone") >= 0,
                   "user presets are found again from disk");
        }

        tempFolder.deleteRecursively();
    }

    void testUpdates()
    {
        std::printf ("\n-- updates --\n");

        check (Updates::isNewer ("0.2.1", "0.2.0") && Updates::isNewer ("0.10.0", "0.9.9") && Updates::isNewer ("1.0", "0.9.9")
                && Updates::isNewer ("0.2.0.1", "0.2.0"), "a newer version is recognised");
        check (! Updates::isNewer ("0.2.0", "0.2.0") && ! Updates::isNewer ("0.2", "0.2.0") && ! Updates::isNewer ("0.1.9", "0.2.0")
                && ! Updates::isNewer ("", "0.2.0") && ! Updates::isNewer ("0.3.0-beta", "0.2.0"), "...and the same, an older or a strange one is not");

        const juce::String hash = juce::String::repeatedString ("ab", 32);
        auto answer = [&] (const juce::String& tag, const juce::String& name, const juce::String& url, const juce::String& digest,
                           const juce::String& size = "9000000", const juce::String& extra = {})
        {
            return Updates::parseRelease ("{\"tag_name\":\"" + tag + "\"," + extra + "\"assets\":[{\"name\":\"Tini-9.1.0-win64.zip\",\"size\":5},"
                                          "{\"name\":\"" + name + "\",\"size\":" + size + ",\"browser_download_url\":\"" + url + "\",\"digest\":" + digest + "}]}");
        };
        const juce::String name = "Tini-9.1.0-Setup.exe", url = "https://github.com/Sezergumus/tini/releases/download/v9.1.0/" + name,
                           digest = "\"sha256:" + hash + "\"";

        const auto good = answer ("v9.1.0", name, url, digest);
        check (good.version == "9.1.0" && good.url == url && good.sha256 == hash && good.size == 9000000, "the setup program of a release is found");
        check (! answer ("v9.1.0", "Other.exe", url, digest).isValid(), "a release without a setup program is not offered");
        check (! answer ("v9.1.0", name, "https://example.com/" + name, digest).isValid(), "a setup program from another address is refused");
        check (! answer ("v9.1.0", name, url, "null").isValid() && ! answer ("v9.1.0", name, url, "\"sha256:12\"").isValid(),
                "...and one without a checksum");
        check (! answer ("v9.1.0", name, url, digest, "0").isValid() && ! answer ("v9.1.0", name, url, digest, "900000000").isValid(),
                "...and one with an impossible size");
        check (! answer ("v9.1.0", name, url, digest, "9000000", "\"prerelease\":true,").isValid(), "a pre-release is not offered");
        check (! Updates::parseRelease ("<html>").isValid() && ! Updates::parseRelease ("").isValid() && ! Updates::parseRelease ("[]").isValid(),
                "an answer that is no release is ignored");

        Updates updates;
        updates.checkIfDue();
        updates.install();
        check (updates.getStatus().state == Updates::State::none && ! updates.getStatus().checked, "the tests never ask GitHub");
    }

    void testPresetEditing()
    {
        std::printf ("\n-- renaming and deleting presets --\n");

        auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                          .getChildFile ("nfa_preset_edit_" + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));

        {
            Prepared a;
            auto& p = a.proc;
            p.presets.setUserFolder (folder);
            const int numFactory = p.presets.getNumFactory();

            setParam (p, "DRIVE", 31.0f);
            p.saveCurrentAsPreset ("Alpha");
            setParam (p, "DRIVE", 62.0f);
            p.saveCurrentAsPreset ("Bravo");
            check (p.presets.size() == numFactory + 2, "two user presets exist");

            // rename
            const int bravo = p.presets.indexOf ("Bravo");
            check (p.getCurrentPresetIndex() == bravo, "the last saved preset is current");
            check (p.renamePreset (bravo, "  Zulu  ").wasOk(), "a user preset can be renamed");
            check (p.presets.indexOf ("Bravo") < 0 && p.presets.indexOf ("Zulu") >= numFactory, "the old name is gone, the new one is listed");
            check (p.getCurrentPresetIndex() == p.presets.indexOf ("Zulu"), "renaming the current preset keeps it current");
            check (! folder.getChildFile ("Bravo.nfpreset").exists() && folder.getChildFile ("Zulu.nfpreset").existsAsFile(),
                   "the file follows the name");

            p.loadPreset (p.presets.indexOf ("Alpha"));
            p.loadPreset (p.presets.indexOf ("Zulu"));
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 62.0f) < 0.01f, "a renamed preset keeps its settings");

            check (p.renamePreset (p.presets.indexOf ("Zulu"), "alpha").failed(), "renaming onto another user preset is refused");
            check (p.renamePreset (p.presets.indexOf ("Zulu"), "Default").failed(), "renaming to a factory name is refused");
            check (p.renamePreset (p.presets.indexOf ("Zulu"), "").failed(), "renaming to nothing is refused");
            check (p.renamePreset (0, "Mine").failed(), "factory presets cannot be renamed");
            check (p.renamePreset (p.presets.indexOf ("Zulu"), "ZULU").wasOk() && p.presets.indexOf ("ZULU") >= 0,
                   "changing only the capitals works");

            // delete
            check (! p.deletePreset (0), "factory presets cannot be deleted");
            const int alpha = p.presets.indexOf ("Alpha");
            check (p.deletePreset (alpha), "a user preset can be deleted");
            check (p.presets.indexOf ("Alpha") < 0 && p.presets.size() == numFactory + 1, "the deleted preset is gone from the list");
            check (folder.getNumberOfChildFiles (juce::File::findFiles, "*.nfpreset") == 1, "...and from disk");
            check (p.getCurrentPresetIndex() >= 0, "deleting another preset leaves the current one alone");

            const float driveBefore = p.apvts.getRawParameterValue ("DRIVE")->load();
            check (p.deletePreset (p.getCurrentPresetIndex()), "the current preset can be deleted too");
            check (p.getCurrentPresetIndex() == -1 && p.isPresetModified(), "the setup becomes untitled and can be saved again");
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - driveBefore) < 0.01f, "...and keeps its settings");
        }

        folder.deleteRecursively();
    }
}

namespace
{
    std::vector<float> makeSine (double freq, double fs, int n, float amp = 0.3f, double phase = 0.0)
    {
        std::vector<float> v ((size_t) n);
        for (int i = 0; i < n; ++i)
            v[(size_t) i] = amp * (float) std::sin (juce::MathConstants<double>::twoPi * freq * (double) i / fs + phase);
        return v;
    }

    float centsBetween (double measured, double expected) { return (float) (1200.0 * std::log2 (measured / expected)); }


    //==========================================================================
    bool waitForPedalNam (TiniAudioProcessor& p, int copy)
    {
        for (int i = 0; i < 500; ++i)
        {
            const auto state = p.pedalNam[(size_t) copy].getStatus().state;
            if (state == NamEngine::Status::State::ready || state == NamEngine::Status::State::failed)
                break;
            juce::Thread::sleep (10);
        }
        run (p, 2, [] (int, juce::AudioBuffer<float>&) {});
        return p.pedalNam[(size_t) copy].getStatus().state == NamEngine::Status::State::ready;
    }

    void testNamMetadata()
    {
        std::printf ("\n-- NAM metadata and library sections --\n");

        const auto models = juce::File (__FILE__).getParentDirectory().getChildFile ("models");

        const auto wave = NamMetadata::read (models.getChildFile ("test_wavenet.nam"));
        check (wave.found && wave.gearType == "amp" && wave.make == "Darkglass Electronics"
                   && wave.model == "Microtubes 900 v2" && wave.toneType == "clean" && wave.name == "Test Model",
               "the metadata of a model file is read (" + wave.gearType + ", " + wave.gearLine() + ")");
        check (wave.detailLine().endsWith ("clean"), "...and the detail line ends with the tone type: " + wave.detailLine());

        // a container model keeps its metadata inside the first submodel
        const auto a2 = NamMetadata::read (models.getChildFile ("test_a2.nam"));
        check (a2.found, "metadata nested in a container model is found");

        // text parsing: braces and quotes inside strings do not confuse the matcher
        const auto tricky = NamMetadata::parse (R"({"version":"0.5.4","metadata":{"name":"a } \" { b","gear_type":"Pedal","tone_type":"hi_gain","x":{"y":1}},"weights":[1,2,3]})");
        check (tricky.found && tricky.name == "a } \" { b" && tricky.gearType == "pedal" && tricky.toneType == "hi_gain",
               "braces and escaped quotes inside strings are handled");
        check (tricky.detailLine() == "hi gain", "an underscore in the tone type reads as a space");
        check (! NamMetadata::parse ("{\"version\":\"1\",\"weights\":[0]}").found, "a file without metadata reports none");
        check (! NamMetadata::parse ("{\"metadata\":{\"name\":\"cut off").found, "a cut off metadata object reports none");
        check (! NamMetadata::read (models.getChildFile ("missing.nam")).found, "a missing file reports none");

        // editing: only the metadata object changes, the rest of the file stays as it was
        {
            auto scratch = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tini_meta_write_test");
            scratch.deleteRecursively();
            scratch.createDirectory();

            for (const char* name : { "test_wavenet.nam", "test_a2.nam" })
            {
                const auto copy = scratch.getChildFile (name);
                models.getChildFile (name).copyFileTo (copy);
                const auto original = copy.loadFileAsString();
                const auto was = NamMetadata::read (copy);

                auto edited = was;
                edited.make = "Mesa/Boogie";
                edited.model = "Dual \"Rectifier\"";
                edited.gearType = "pedal_amp";
                edited.toneType = "";

                const auto result = NamMetadata::write (copy, edited);
                const auto now = NamMetadata::read (copy);
                check (result.wasOk() && now.found && now.make == "Mesa/Boogie" && now.model == "Dual \"Rectifier\""
                           && now.gearType == "pedal_amp" && now.toneType.isEmpty() && now.name == was.name,
                       juce::String (name) + ": make, model, type and tone are written, the name is left alone");

                // outside the metadata object nothing moved: the text before and after it is identical
                int s1 = 0, e1 = 0, s2 = 0, e2 = 0;
                const auto text = copy.loadFileAsString();
                NamMetadata::findMetadataRange (original, s1, e1);
                NamMetadata::findMetadataRange (text, s2, e2);
                check (original.substring (0, s1) == text.substring (0, s2) && original.substring (e1) == text.substring (e2),
                       juce::String (name) + ": the weights and the rest of the file are untouched");

                // writing the same values again changes nothing, not even the file
                const auto stamp = copy.getLastModificationTime();
                juce::Thread::sleep (30);
                check (NamMetadata::write (copy, now).wasOk() && copy.getLastModificationTime() == stamp,
                       juce::String (name) + ": unchanged values do not rewrite the file");
            }

            // a file with no metadata gets an object; a key that is missing is added
            {
                const auto bare = scratch.getChildFile ("bare.nam");
                bare.replaceWithText (R"({"version":"0.5.4","weights":[0.1,0.2],"sample_rate":48000})");
                NamMetadata::Info info;
                info.make = "Fender";
                info.gearType = "amp";
                check (NamMetadata::write (bare, info).wasOk() && NamMetadata::read (bare).make == "Fender"
                           && NamMetadata::read (bare).gearType == "amp"
                           && bare.loadFileAsString().contains ("\"sample_rate\":48000"),
                       "a model without metadata gets a metadata object");

                const auto partial = scratch.getChildFile ("partial.nam");
                partial.replaceWithText (R"({"metadata":{"name":"x","loudness":-14.5},"weights":[1]})");
                info.model = "Twin";
                check (NamMetadata::write (partial, info).wasOk() && NamMetadata::read (partial).model == "Twin"
                           && partial.loadFileAsString().contains ("\"loudness\":-14.5"),
                       "missing keys are added to the metadata, the other keys stay");

                check (NamMetadata::write (scratch.getChildFile ("missing.nam"), info).failed(), "a missing file is an error");
            }

            scratch.deleteRecursively();
        }

        // gear type -> library section
        using Kind = FileLibrary::Kind;
        auto kindOf = [] (const char* gear, Kind fallback)
        {
            Kind k = fallback;
            FileLibrary::kindOfGearType (gear, k);
            return k;
        };
        check (kindOf ("amp", Kind::other) == Kind::amps && kindOf ("preamp", Kind::other) == Kind::amps, "amp and preamp go to Amps");
        check (kindOf ("pedal", Kind::amps) == Kind::pedals, "a pedal goes to Pedals");
        check (kindOf ("amp_cab", Kind::amps) == Kind::other && kindOf ("amp_pedal_cab", Kind::amps) == Kind::other
                   && kindOf ("pedal_amp", Kind::amps) == Kind::other && kindOf ("studio", Kind::amps) == Kind::other,
               "everything else goes to Other");
        check (kindOf ("", Kind::pedals) == Kind::pedals, "no gear type keeps the caller's default");

        Kind k;
        check (FileLibrary::kindOfFile (models.getChildFile ("test_wavenet.nam"), k) && k == Kind::amps, "an amp model file is sorted into Amps");
        check (FileLibrary::kindOfFile (models.getChildFile ("missing.nam"), k, Kind::pedals) && k == Kind::pedals,
               "a model file without metadata goes to the default folder");
        check (FileLibrary::kindOfFile (juce::File ("x.wav"), k) && k == Kind::cabs && ! FileLibrary::kindOfFile (juce::File ("x.png"), k),
               "audio is a cab IR, other files are refused");

        // the old IRs folder becomes Cabs once
        const auto saved = FileLibrary::rootOverride();
        const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tini_meta_test");
        temp.deleteRecursively();
        FileLibrary::rootOverride() = temp;
        temp.getChildFile ("IRs").createDirectory();
        temp.getChildFile ("IRs").getChildFile ("Old.wav").replaceWithText ("x");
        FileLibrary::ensureFolders();
        check (! temp.getChildFile ("IRs").exists() && temp.getChildFile ("Cabs").getChildFile ("Old.wav").existsAsFile(),
               "an older IRs folder becomes Cabs");
        check (FileLibrary::resolveSaved (temp.getChildFile ("IRs").getChildFile ("Old.wav")) == temp.getChildFile ("Cabs").getChildFile ("Old.wav"),
               "...and a saved IR path follows it");
        check (temp.getChildFile ("Amps").isDirectory() && temp.getChildFile ("Pedals").isDirectory() && temp.getChildFile ("Other").isDirectory(),
               "all four library folders exist");

        // metadata far into a big file, behind letters that take more than one byte
        {
            const auto file = temp.getChildFile ("late.nam");
            const auto text = juce::String::fromUTF8 ("{\"note\": \"g\xc3\xbcm\xc3\xbc\xc5\x9f\", \"weights\": [")
                            + juce::String::repeatedString ("0.123456789, ", 60000) + juce::String::fromUTF8 ("0], \"metadata\": {\"gear_make\": \"\xc3\x96zel\", \"gear_type\": \"amp\"}}");
            file.replaceWithText (text, false, false, nullptr);

            const double start = juce::Time::getMillisecondCounterHiRes();
            auto info = NamMetadata::read (file);
            const double ms = juce::Time::getMillisecondCounterHiRes() - start;
            check (info.found && info.make == juce::String::fromUTF8 ("\xc3\x96zel"), "metadata at the end of a big file is found");
            check (ms < 100.0, "...quickly (" + juce::String (ms, 1) + " ms)");

            const auto nested = NamMetadata::parse ("{\"config\": {\"submodels\": [{\"model\": {\"metadata\": {\"gain\": 1}}}]}, \"metadata\": {\"gear_make\": \"Ibanez\"}}");
            check (nested.make == "Ibanez", "the metadata of a model inside the file is not taken for the file's own");

            info.model = "Twin";
            check (NamMetadata::write (file, info).wasOk() && NamMetadata::read (file) == info
                       && file.loadFileAsString().startsWith (text.upToFirstOccurrenceOf ("\"metadata\"", false, false)),
                   "...and editing it leaves everything before it alone");
            file.deleteFile();
        }

        // the cache reads on a background thread
        {
            NamMetadata::Cache cache;
            const auto file = models.getChildFile ("test_wavenet.nam");
            check (! cache.get (file).found, "the cache answers at once with nothing for a new file");
            for (int i = 0; i < 200 && ! cache.isIdle(); ++i)
                juce::Thread::sleep (10);
            check (cache.get (file).found && cache.get (file).gearType == "amp", "...and knows the file once the background read is done");
            check (cache.getNow (models.getChildFile ("test_a2.nam")).found, "getNow reads on the calling thread");
        }

        FileLibrary::rootOverride() = saved;
        temp.deleteRecursively();
    }

    void testCapturePedal()
    {
        std::printf ("\n-- Capture pedal (NAM model of a pedal) --\n");

        constexpr int capture = 7;   // type of the Capture pedal; its copy 0 is item 7
        const int from = 20 * blockSize;

        // chain orders saved before the Capture pedal existed have 22 entries and are renumbered
        {
            const juce::String oldDefault = "0,1,2,3,21,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20";
            PedalCatalog::ChainOrder migrated {};
            check (PedalCatalog::orderFromString (oldDefault, migrated), "an order from before the Capture pedal is accepted");
            check (std::equal (migrated.begin(), migrated.begin() + 9, PedalCatalog::defaultOrder().begin()),
                   "...and an old default order becomes the new default chain: " + PedalCatalog::orderToString (migrated));

            // amp first, a reverb copy in front: everything keeps its relative place, Capture goes right before the amp
            const juce::String custom = "21,6,0,1,2,3,4,5,7,8,9,10,11,12,13,14,15,16,17,18,19,20";
            check (PedalCatalog::orderFromString (custom, migrated), "a rearranged old order is accepted");

            const auto ampAt = (int) (std::find (migrated.begin(), migrated.end(), PedalCatalog::ampItem) - migrated.begin());
            check (PedalCatalog::isValidOrder (migrated) && ampAt == 1 && migrated[0] == capture,
                   "...the new pedal is parked right before the amp: " + PedalCatalog::orderToString (migrated));
            check (migrated[2] == PedalCatalog::cabItem && migrated[3] == 6 && migrated[4] == 0 && migrated[5] == 1, "...and the old items keep their places");

            // a second copy of a pedal keeps being the same pedal under the new numbering
            const juce::String copies = "0,1,2,3,21,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20";
            PedalCatalog::orderFromString (copies, migrated);
            const int boost2 = PedalCatalog::makeItem (2, 1);
            check (std::find (migrated.begin(), migrated.end(), boost2) != migrated.end(), "copies of the old pedals survive");

            check (! PedalCatalog::orderFromString ("0,0,2,3,21,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20", migrated),
                   "an old order with a repeated item is refused");
            check (! PedalCatalog::orderFromString ("0,1,2", migrated), "a short order is refused");

            // a saved session of the old kind loads with its arrangement
            Prepared a;
            juce::MemoryBlock state;
            a.proc.getStateInformation (state);
            auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
            if (xml != nullptr)
            {
                xml->setAttribute ("chain", custom);
                juce::MemoryBlock patched;
                juce::AudioProcessor::copyXmlToBinary (*xml, patched);
                a.proc.setStateInformation (patched.getData(), (int) patched.getSize());
                check (a.proc.getChainOrder()[0] == capture && a.proc.getChainOrder()[1] == PedalCatalog::ampItem,
                       "an old session keeps its chain order (amp first)");
            }
        }

        // no model: the pedal passes the signal through
        {
            const auto plain = sineThrough (0.05f, [] (auto&) {});
            const auto empty = sineThrough (0.05f, [] (auto& p) { addPedal (p, "CAP"); });
            check (differenceRms (plain, empty, from) < 1.0e-6f, "a Capture pedal without a model changes nothing");
        }

        // with a model it colours the sound; mix 0 puts the dry signal back; the output knob scales it
        {
            const auto plain = sineThrough (0.05f, [] (auto&) {});

            juce::AudioBuffer<float> wet, dry, loud;
            {
                Prepared a;
                makeTransparent (a.proc);
                addPedal (a.proc, "CAP");
                a.proc.loadPedalModel (0, testModel());
                check (waitForPedalNam (a.proc, 0), "a model can be loaded into the Capture pedal");
                wet = run (a.proc, 40, sineInput (0.05f));

                setParam (a.proc, "CAP_MIX", 0.0f);
                dry = run (a.proc, 40, sineInput (0.05f));
            }
            {
                Prepared a;
                makeTransparent (a.proc);
                addPedal (a.proc, "CAP");
                setParam (a.proc, "CAP_OUT", 6.0f);
                a.proc.loadPedalModel (0, testModel());
                waitForPedalNam (a.proc, 0);
                loud = run (a.proc, 40, sineInput (0.05f));
            }

            check (differenceRms (plain, wet, from) > 1.0e-4f, "the model changes the sound (difference " + juce::String (differenceRms (plain, wet, from), 5) + ")");
            check (differenceRms (plain, dry, from) < 1.0e-4f, "CAP_MIX 0 % is the dry signal again");

            const float ratio = rms (loud, 0, from) / rms (wet, 0, from);
            check (std::abs (ratio - juce::Decibels::decibelsToGain (6.0f)) < 0.05f,
                   "CAP_OUT +6 dB doubles the output (ratio " + juce::String (ratio, 3) + ")");
        }

        // a removed pedal or a bypassed one does nothing even with a model
        {
            const auto plain = sineThrough (0.05f, [] (auto&) {});

            auto withModel = [&] (bool added, bool on)
            {
                Prepared a;
                makeTransparent (a.proc);
                a.proc.loadPedalModel (0, testModel());
                waitForPedalNam (a.proc, 0);
                if (added)
                    addPedal (a.proc, "CAP", on);
                return run (a.proc, 40, sineInput (0.05f));
            };

            check (differenceRms (plain, withModel (false, true), from) < 1.0e-6f, "a pedal that is not in the chain does nothing");
            check (differenceRms (plain, withModel (true, false), from) < 1.0e-6f, "a bypassed Capture pedal does nothing");
        }

        // each copy has its own model; the session and presets remember them
        {
            juce::MemoryBlock state;
            auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("nfa_capture_" + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
            {
                Prepared a;
                a.proc.presets.setUserFolder (folder);
                a.proc.loadPedalModel (1, testModel());
                check (waitForPedalNam (a.proc, 1), "the second copy loads its own model");
                check (! a.proc.pedalNam[0].hasModel() && a.proc.pedalNam[1].hasModel(), "...the first copy stays empty");
                a.proc.getStateInformation (state);
                a.proc.saveCurrentAsPreset ("Capture Test");
            }

            Prepared b;
            b.proc.presets.setUserFolder (folder);
            b.proc.setStateInformation (state.getData(), (int) state.getSize());
            check (waitForPedalNam (b.proc, 1) && b.proc.pedalNam[1].getFile() == testModel(), "the session restores the pedal's model");
            check (b.proc.pedalNam[0].getFile() == juce::File(), "...and leaves the other copy empty");

            b.proc.unloadPedalModel (1);
            b.proc.loadPreset (b.proc.presets.indexOf ("Capture Test"));
            check (waitForPedalNam (b.proc, 1) && b.proc.pedalNam[1].getFile() == testModel(), "a preset restores the pedal's model");

            folder.deleteRecursively();
        }

        // the pool of NAM pedals is much bigger than the three copies of a built-in pedal
        {
            const int last = PedalCatalog::namCopies - 1;
            const int lastItem = PedalCatalog::makeItem (PedalCatalog::captureType, last);
            check (PedalCatalog::namCopies > PedalCatalog::maxCopies * 2, "there are many NAM pedal copies (" + juce::String (PedalCatalog::namCopies) + ")");
            check (PedalCatalog::typeOf (lastItem) == PedalCatalog::captureType && PedalCatalog::copyOf (lastItem) == last
                       && PedalCatalog::makeItem (PedalCatalog::captureType, 2) == 2 * PedalCatalog::count + PedalCatalog::captureType,
                   "item numbers of the extra copies map back to type and copy");
            check (PedalCatalog::isValidOrder (PedalCatalog::defaultOrder()), "the default order lists every item once");

            // an order of the layout before the pool grew (25 entries) is kept as it is
            {
                const auto base = PedalCatalog::defaultOrder();
                std::vector<int> old (base.begin(), base.begin() + PedalCatalog::ampItem + 2);
                old.erase (std::find (old.begin(), old.end(), PedalCatalog::cabItem));
                std::swap (old[0], old[4]);

                juce::StringArray text;
                for (int item : old)
                    text.add (juce::String (item));

                PedalCatalog::ChainOrder migrated {};
                check (PedalCatalog::orderFromString (text.joinIntoString (","), migrated)
                           && migrated[0] == old[0] && migrated[4] == old[4] && PedalCatalog::isValidOrder (migrated),
                       "an order with 25 entries is accepted and keeps its arrangement");
            }

            // the last copy has its own parameters, model and session entry
            Prepared a;
            check (a.proc.apvts.getParameter (PedalCatalog::addedId (lastItem)) != nullptr
                       && a.proc.apvts.getParameter (PedalCatalog::knobId (lastItem, 2)) != nullptr
                       && a.proc.apvts.getParameter (PedalCatalog::onId (lastItem)) != nullptr,
                   "the last NAM copy has its parameters (" + PedalCatalog::addedId (lastItem) + ")");
            check (a.proc.apvts.getParameter (PedalCatalog::suffixedId ("GATE_ADDED", 3)) == nullptr, "...while built-in pedals still stop at three copies");

            makeTransparent (a.proc);
            const auto plain = sineThrough (0.05f, [] (auto&) {});
            setParam (a.proc, PedalCatalog::addedId (lastItem), 1.0f);
            a.proc.loadPedalModel (last, testModel());
            check (waitForPedalNam (a.proc, last), "a model loads into the last copy");
            const auto wet = run (a.proc, 40, sineInput (0.05f));
            check (differenceRms (plain, wet, 20 * blockSize) > 1.0e-4f, "the last NAM copy processes the signal");

            juce::MemoryBlock state;
            a.proc.getStateInformation (state);
            Prepared b;
            b.proc.setStateInformation (state.getData(), (int) state.getSize());
            check (waitForPedalNam (b.proc, last) && b.proc.pedalNam[(size_t) last].getFile() == testModel(),
                   "the session restores the model of the last copy");
        }
    }

    //==========================================================================
    void testRigGain()
    {
        std::printf ("\n-- input / output gain (footer sliders) --\n");

        auto outputPeakFor = [] (TiniAudioProcessor& p)
        {
            auto out = run (p, 12, [] (int, juce::AudioBuffer<float>& buf)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < buf.getNumSamples(); ++i)
                        buf.setSample (ch, i, 0.05f * (float) std::sin (0.07 * i));
            });
            // judge the last blocks only: the gain ramp has settled by then
            return out.getMagnitude (0, out.getNumSamples() - 2 * blockSize, 2 * blockSize);
        };

        {
            Prepared a;
            auto& p = a.proc;
            makeTransparent (p);

            const float base = outputPeakFor (p);
            check (base > 0.0f, "the chain passes a signal (peak " + juce::String (base, 4) + ")");

            setParam (p, "OUT_GAIN", -6.0f);
            const float quieter = outputPeakFor (p);
            check (std::abs (quieter / base - juce::Decibels::decibelsToGain (-6.0f)) < 0.01f,
                   "OUT_GAIN -6 dB halves the output (ratio " + juce::String (quieter / base, 3) + ")");

            setParam (p, "OUT_GAIN", 0.0f);
            setParam (p, "IN_GAIN", 6.0f);
            p.inputPeak.store (0.0f);
            run (p, 4, [] (int, juce::AudioBuffer<float>& buf)
            {
                for (int ch = 0; ch < 2; ++ch)
                    buf.setSample (ch, 3, 0.1f);
            });
            check (std::abs (p.inputPeak.load() - 0.1f * juce::Decibels::decibelsToGain (6.0f)) < 0.002f,
                   "IN_GAIN +6 dB is applied before the input meter (" + juce::String (p.inputPeak.load(), 4) + ")");
            setParam (p, "IN_GAIN", 0.0f);
        }

        // rig levels belong to the setup: a preset neither stores nor changes them
        {
            Prepared a;
            auto& p = a.proc;
            auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("nfa_rig_gain_" + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
            p.presets.setUserFolder (folder);

            setParam (p, "IN_GAIN", 6.0f);
            setParam (p, "OUT_GAIN", -3.0f);
            setParam (p, "DRIVE", 31.0f);
            p.saveCurrentAsPreset ("Gain Test");

            setParam (p, "IN_GAIN", -9.0f);
            setParam (p, "OUT_GAIN", 4.0f);
            setParam (p, "DRIVE", 80.0f);

            p.loadPreset (p.presets.indexOf ("Gain Test"));
            check (std::abs (p.apvts.getRawParameterValue ("DRIVE")->load() - 31.0f) < 0.01f, "the preset restores the tone");
            check (std::abs (p.apvts.getRawParameterValue ("IN_GAIN")->load() + 9.0f) < 0.01f
                       && std::abs (p.apvts.getRawParameterValue ("OUT_GAIN")->load() - 4.0f) < 0.01f,
                   "...but leaves the input / output gain as they were");

            p.loadPreset (0);   // factory / default
            check (std::abs (p.apvts.getRawParameterValue ("IN_GAIN")->load() + 9.0f) < 0.01f,
                   "a factory preset does not reset the input gain either");

            // the session (state) does keep them
            juce::MemoryBlock state;
            p.getStateInformation (state);
            setParam (p, "IN_GAIN", 0.0f);
            p.setStateInformation (state.getData(), (int) state.getSize());
            check (std::abs (p.apvts.getRawParameterValue ("IN_GAIN")->load() + 9.0f) < 0.01f, "the session saves the input gain");

            folder.deleteRecursively();
        }
    }

    void testTuner()
    {
        std::printf ("\n-- tuner --\n");

        PitchDetector detector;

        // pure tones across the guitar and bass range, at the common sample rates
        for (double fs : { 44100.0, 48000.0, 96000.0 })
        {
            const int n = PitchDetector::samplesNeeded (fs) + 777;
            for (double f : { 41.20, 82.41, 110.0, 196.0, 329.63, 440.0, 987.77 })
            {
                auto sine = makeSine (f, fs, n);
                const auto r = detector.detect (sine.data(), n, fs);
                check (r.valid() && std::abs (centsBetween (r.frequency, f)) < 1.0f,
                       juce::String (f, 2) + " Hz at " + juce::String (fs / 1000.0, 1) + " kHz is read within 1 cent ("
                           + juce::String (r.frequency, 3) + " Hz, " + juce::String (centsBetween (r.frequency, f), 2) + " cents)");
            }
        }

        // a note that is 10 cents sharp
        {
            const double f = 440.0 * std::pow (2.0, 10.0 / 1200.0);
            auto sine = makeSine (f, 48000.0, 6000);
            const auto r = detector.detect (sine.data(), (int) sine.size(), 48000.0);
            const auto note = PitchDetector::describe (r.frequency, 440.0f);
            check (r.valid() && note.name == "A" && note.octave == 4 && std::abs (note.cents - 10.0f) < 1.0f,
                   "+10 cents: " + note.name + juce::String (note.octave) + " " + juce::String (note.cents, 2) + " cents");
        }

        // a guitar string is not a sine: strong harmonics (the second one louder than the first) must not fool it
        {
            const double f = 110.0, fs = 48000.0;
            const int n = 6000;
            std::vector<float> v ((size_t) n, 0.0f);
            const float amps[] = { 0.15f, 0.30f, 0.20f, 0.10f, 0.05f };
            for (int h = 0; h < 5; ++h)
            {
                auto part = makeSine (f * (h + 1), fs, n, amps[h], 0.7 * h);
                for (int i = 0; i < n; ++i)
                    v[(size_t) i] += part[(size_t) i];
            }
            const auto r = detector.detect (v.data(), n, fs);
            check (r.valid() && std::abs (centsBetween (r.frequency, f)) < 2.0f,
                   "a loud second harmonic does not change the answer: " + juce::String (r.frequency, 2) + " Hz");
        }

        // noise and silence have no pitch
        {
            juce::Random random (42);
            std::vector<float> noise (6000);
            for (auto& x : noise)
                x = 0.3f * (random.nextFloat() * 2.0f - 1.0f);
            const auto r = detector.detect (noise.data(), (int) noise.size(), 48000.0);
            check (! r.valid() || r.confidence < 0.8f, "white noise has no clear pitch (confidence " + juce::String (r.confidence, 2) + ")");

            std::vector<float> silence (6000, 0.0f);
            check (! detector.detect (silence.data(), (int) silence.size(), 48000.0).valid(), "silence has no pitch");

            auto quiet = makeSine (196.0, 48000.0, 6000, 0.0005f);
            check (! detector.detect (quiet.data(), (int) quiet.size(), 48000.0).valid(), "a signal below the noise floor is ignored");

            auto few = makeSine (196.0, 48000.0, 500);
            check (! detector.detect (few.data(), (int) few.size(), 48000.0).valid(), "too few samples give no answer");
        }

        // note names
        {
            auto e2 = PitchDetector::describe (82.41f);
            auto c4 = PitchDetector::describe (261.63f);
            auto g3 = PitchDetector::describe (196.0f);
            auto a4at432 = PitchDetector::describe (432.0f, 432.0f);
            check (e2.name == "E" && e2.octave == 2 && std::abs (e2.cents) < 1.0f, "82.41 Hz is E2");
            check (c4.name == "C" && c4.octave == 4, "261.63 Hz is C4");
            check (g3.name == "G" && g3.octave == 3, "196 Hz is G3");
            check (a4at432.name == "A" && a4at432.octave == 4 && std::abs (a4at432.cents) < 0.01f, "the reference pitch moves the scale (A4 = 432 Hz)");
            check (PitchDetector::describe (466.16f).name == "A#", "sharps are named with #");
        }

        // the processor FIFO: nothing is copied while the tuner is closed
        {
            Prepared pr;
            auto& p = pr.proc;
            float scratch[4096];

            long position = 0;   // the sine continues across calls
            auto feed = [&] (double f, int blocks)
            {
                auto out = run (p, blocks, [&] (int b, juce::AudioBuffer<float>& buf)
                {
                    auto sine = makeSine (f, sampleRate, blockSize, 0.25f, juce::MathConstants<double>::twoPi * f * (double) (position + (long) b * blockSize) / sampleRate);
                    for (int ch = 0; ch < 2; ++ch)
                        buf.copyFrom (ch, 0, sine.data(), blockSize);
                });
                position += (long) blocks * blockSize;
                return out;
            };

            feed (196.0, 4);
            check (p.readTunerSamples (scratch, 4096) == 0, "the tuner FIFO stays empty while the tuner is closed");

            p.setTunerActive (true);
            check (p.isTunerActive(), "the tuner can be switched on");
            feed (196.0, 4);
            const int got = p.readTunerSamples (scratch, 4096);
            check (got == 4 * blockSize, "an open tuner collects the input (" + juce::String (got) + " samples)");

            // end to end: the samples the UI reads give the right note
            std::vector<float> window;
            for (int i = 0; i < 12; ++i)
            {
                feed (196.0, 1);
                const int n = p.readTunerSamples (scratch, 4096);
                window.insert (window.end(), scratch, scratch + n);
            }
            const auto r = detector.detect (window.data(), (int) window.size(), sampleRate);
            const auto note = PitchDetector::describe (r.frequency);
            check (r.valid() && note.name == "G" && note.octave == 3 && std::abs (note.cents) < 3.0f,
                   "the FIFO feeds the detector: " + note.name + juce::String (note.octave) + " " + juce::String (note.cents, 2) + " cents");

            // mute silences the output only while the tuner is open
            auto loud = feed (196.0, 2);
            check (loud.getMagnitude (0, 0, loud.getNumSamples()) > 0.001f, "the output is audible by default");

            p.setTunerMute (true);
            auto muted = feed (196.0, 2);
            check (muted.getMagnitude (0, 0, muted.getNumSamples()) == 0.0f, "Mute silences the output while the tuner is open");

            p.setTunerActive (false);
            check (! p.isTunerMuted(), "closing the tuner lifts the mute");
            auto after = feed (196.0, 2);
            check (after.getMagnitude (0, 0, after.getNumSamples()) > 0.001f, "...and the output is audible again");

            p.setTunerMute (true);   // a stray mute without the tuner must not silence anything
            auto stray = feed (196.0, 2);
            check (stray.getMagnitude (0, 0, stray.getNumSamples()) > 0.001f, "mute has no effect while the tuner is closed");
            p.setTunerMute (false);

            // a slow reader loses the newest samples but the FIFO never overruns
            p.setTunerActive (true);
            feed (196.0, 100);
            check (p.readTunerSamples (scratch, 4096) == 4096, "a backed-up FIFO still delivers whole reads");
            p.setTunerActive (false);
            p.setTunerActive (true);
            check (p.readTunerSamples (scratch, 4096) == 0, "switching the tuner on starts with an empty FIFO");
            p.setTunerActive (false);
        }
    }
}

//==============================================================================
// Muted start of the standalone, the mute fade, undo / redo and A/B
void testMuteAndHistory()
{
    std::printf ("\nMuted start, undo and A/B\n");

    auto level = [] (TiniAudioProcessor& p, int blocks)
    {
        juce::MidiBuffer midi;
        float last = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            juce::AudioBuffer<float> buf (2, 512);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    buf.setSample (ch, i, 0.25f * std::sin (juce::MathConstants<float>::twoPi * 220.0f * (float) (b * 512 + i) / 48000.0f));
            p.processBlock (buf, midi);
            last = buf.getMagnitude (0, 512);
        }
        return last;
    };

    {
        TiniAudioProcessor plugin;
        check (! plugin.isOutputMuted(), "a plugin in a DAW never starts muted");
    }

    juce::MemoryBlock loudStart;
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        TiniAudioProcessor p;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        p.prepareToPlay (48000.0, 512);
        p.setRateAndBufferSizeDetails (48000.0, 512);

        check (p.isOutputMuted() && level (p, 20) == 0.0f, "the standalone starts silent");
        check (p.inputPeak.load() > 0.2f, "...while the input meter still works");

        p.setOutputMuted (false);
        const float early = level (p, 2);
        const float later = level (p, 60);
        check (early > 0.0f && early < later * 0.25f, "unmuting fades the sound in");

        p.setOutputMuted (true);
        level (p, 1);
        check (level (p, 1) == 0.0f, "muting is silent after one block");

        p.setStartMuted (false);
        p.getStateInformation (loudStart);
    }
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        TiniAudioProcessor p;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        p.setStateInformation (loudStart.getData(), (int) loudStart.getSize());
        check (! p.getStartMuted() && ! p.isOutputMuted(), "with Start muted off the next start has sound");
    }

    TiniAudioProcessor p;
    auto set = [&] (const char* id, float v) { auto* param = p.apvts.getParameter (id); param->setValueNotifyingHost (param->convertTo0to1 (v)); };
    auto get = [&] (const char* id) { return p.apvts.getRawParameterValue (id)->load(); };
    auto settle = [&] { for (int i = 0; i < 6; ++i) p.history.poll (false); };
    auto near = [] (float a, float b) { return std::abs (a - b) < 0.05f; };

    settle();
    check (! p.history.canUndo() && ! p.history.canRedo(), "nothing to undo at first");

    for (float v : { 55.0f, 60.0f, 70.0f })   // one drag: the mouse stays down
    {
        set ("DRIVE", v);
        for (int i = 0; i < 6; ++i) p.history.poll (true);
    }
    settle();
    set ("LOW", 8.0f);
    settle();
    p.history.undo();
    check (near (get ("LOW"), 5.0f) && near (get ("DRIVE"), 70.0f), "undo takes back the last change only");
    p.history.undo();
    check (near (get ("DRIVE"), 50.0f) && ! p.history.canUndo(), "a whole drag is one step");
    p.history.redo();
    p.history.redo();
    settle();
    check (near (get ("DRIVE"), 70.0f) && near (get ("LOW"), 8.0f) && ! p.history.canRedo(), "redo brings both back");

    set ("MID", 9.0f);
    p.history.undo();   // right away, before the change has settled
    check (near (get ("MID"), 5.0f) && near (get ("LOW"), 8.0f), "undo also takes back a change made a moment ago");

    p.history.switchTo (1);
    check (near (get ("DRIVE"), 70.0f), "B starts as a copy of A");
    set ("DRIVE", 20.0f);
    auto order = p.getChainOrder();
    std::swap (order[0], order[1]);
    const auto orderA = p.getChainOrder();
    p.setChainOrder (order);
    p.history.switchTo (0);
    check (near (get ("DRIVE"), 70.0f) && p.getChainOrder() == orderA, "A is as it was, order included");
    p.history.switchTo (1);
    check (near (get ("DRIVE"), 20.0f) && p.getChainOrder() == order, "...and B kept its changes");

    p.loadPreset (2);
    settle();
    p.history.undo();
    check (near (get ("DRIVE"), 20.0f) && p.getCurrentPresetIndex() < 0, "a preset load can be undone, name included");
}

void testGraphsAndTempo()
{
    std::printf ("\nRemovable pedals, gate levels, tempo, stars, dropouts, cab curve\n");

    // the first overdrive can leave the chain, and sessions from before that was possible still have it
    {
        Prepared prepared;
        auto& p = prepared.proc;
        setParam (p, "OD_ADDED", 0.0f);
        setParam (p, "OD_GAIN", 10.0f);
        const auto removed = run (p, 30, sineInput (0.05f));
        Prepared other;
        setParam (other.proc, "OD_ON", 0.0f);
        check (differenceRms (removed, run (other.proc, 30, sineInput (0.05f)), 0) < 1.0e-6f, "a removed overdrive does nothing");

        auto state = p.apvts.copyState();
        for (const auto* id : { "COMP_ADDED", "OD_ADDED", "DELAY_NOTE", "TEMPO" })
            state.removeChild (state.getChildWithProperty ("id", id), nullptr);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*state.createXml(), old);
        p.setStateInformation (old.getData(), (int) old.getSize());
        check (p.apvts.getRawParameterValue ("OD_ADDED")->load() > 0.5f && p.apvts.getRawParameterValue ("COMP_ADDED")->load() > 0.5f,
               "an older session keeps its compressor and overdrive");
        check (p.isSetupDone(), "...and does not get the first-run setup");

        p.loadPreset (p.presets.indexOf ("Funk Clean"));
        check (p.apvts.getRawParameterValue ("OD_ADDED")->load() < 0.5f && p.apvts.getRawParameterValue ("COMP_ADDED")->load() > 0.5f && ! p.isPresetModified(),
               "Funk Clean has no overdrive in its chain");
    }
    {
        TiniAudioProcessor p;
        check (! p.isSetupDone() && ! p.isPresetModified(), "a fresh start is not set up yet and has nothing to save");
    }

    // the gate reports the level where it sits in the chain
    {
        Prepared prepared;
        auto& p = prepared.proc;
        for (const auto* id : { "COMP_ADDED", "OD_ADDED" })
            setParam (p, id, 0.0f);
        setParam (p, "GATE_ADDED", 1.0f);
        setParam (p, "GATE_THRESH", -40.0f);
        auto levels = [&] (float amplitude)
        {
            run (p, 60, sineInput (amplitude));
            p.gateLevels[0].in = p.gateLevels[0].out = -1.0f;
            run (p, 2, sineInput (amplitude));
            return std::pair { p.gateLevels[0].in.load(), p.gateLevels[0].out.load() };
        };
        const auto loud = levels (0.25f), quiet = levels (0.001f);
        check (std::abs (loud.first - 0.25f) < 0.01f && loud.second > 0.2f, "an open gate reports in = out");
        check (std::abs (quiet.first - 0.001f) < 0.0002f && quiet.second < 0.0003f, "a closed gate reports what it takes away");
        setParam (p, "GATE_ON", 0.0f);
        const auto bypassed = levels (0.001f);
        check (bypassed.first == bypassed.second && bypassed.first > 0.0f, "a bypassed gate still shows its level");
    }

    // the compressor reports what it takes away, without its Level knob
    {
        Prepared prepared;
        auto& p = prepared.proc;
        setParam (p, "COMP_SUST", 50.0f);   // threshold -20 dB
        setParam (p, "COMP_ATT", 1.0f);
        setParam (p, "COMP_LVL", 12.0f);
        auto reduction = [&] (float amplitude)
        {
            run (p, 120, sineInput (amplitude));
            p.compLevels[0].in = p.compLevels[0].out = -1.0f;
            run (p, 4, sineInput (amplitude));
            return juce::Decibels::gainToDecibels (p.compLevels[0].in.load() / p.compLevels[0].out.load());
        };
        const float loud = reduction (0.5f), quiet = reduction (0.05f);   // 14 dB over at 4:1 takes about 10.5 dB
        check (loud > 7.0f && loud < 11.5f, "the compressor reports its reduction (" + juce::String (loud, 1) + " dB)");
        check (std::abs (quiet) < 0.1f, "...and nothing below the threshold");
        setParam (p, "COMP_ON", 0.0f);
        check (std::abs (reduction (0.5f)) < 0.01f, "...or while it is bypassed");
    }

    // the tail the Reverb page shows is the tail the reverb has
    for (const auto& [size, damping, hz] : { std::tuple { 0.5f, 0.5f, 200.0f }, std::tuple { 0.5f, 0.5f, 5000.0f }, std::tuple { 0.9f, 0.2f, 5000.0f }, std::tuple { 0.1f, 1.0f, 200.0f } })
    {
        constexpr double rate = 48000.0;
        juce::Reverb reverb;
        reverb.setSampleRate (rate);
        juce::Reverb::Parameters params;
        params.roomSize = size; params.damping = damping; params.wetLevel = 1.0f; params.dryLevel = 0.0f;
        reverb.setParameters (params);
        reverb.reset();

        // a burst of a band around the frequency, then silence
        const float expected = ReverbTail::seconds (size, damping, hz, rate);
        const int burst = 24000, n = burst + (int) (rate * expected);
        std::vector<float> left ((size_t) n), right;
        juce::Random random (3);
        for (int i = 0; i < burst; ++i)
            left[(size_t) i] = random.nextFloat() - 0.5f;
        right = left;
        reverb.processStereo (left.data(), right.data(), n);
        for (int pass = 0; pass < 2; ++pass)
        {
            juce::IIRFilter band;
            band.setCoefficients (juce::IIRCoefficients::makeBandPass (rate, hz, 2.0));
            band.processSamples (left.data(), n);
        }

        // level in two windows after the burst, far apart
        auto level = [&] (float at)
        {
            double sum = 0.0;
            const int from = burst + (int) (at * expected * (float) rate), len = (int) (0.1f * expected * (float) rate);
            for (int i = from; i < from + len; ++i)
                sum += (double) left[(size_t) i] * left[(size_t) i];
            return 10.0 * std::log10 (sum / len + 1.0e-20);
        };
        const float measured = (float) (60.0 * 0.5 * expected / (level (0.1f) - level (0.6f)));
        check (std::abs (measured / expected - 1.0f) < 0.25f, "reverb tail at " + juce::String (hz, 0) + " Hz: shown " + juce::String (expected, 2)
                                                                  + " s, measured " + juce::String (measured, 2) + " s");
    }

    // tempo: the host's wins over the tapped one
    {
        struct Host : juce::AudioPlayHead
        {
            juce::Optional<PositionInfo> getPosition() const override { PositionInfo i; i.setBpm (90.0); return i; }
        } host;
        Prepared prepared;
        auto& p = prepared.proc;
        const int delay = PedalCatalog::makeItem (5, 0);
        setParam (p, "TEMPO", 60.0f);
        setParam (p, "DELAY_TIME", 300.0f);
        check (std::abs (p.getDelayTimeMs (delay) - 300.0f) < 1.0f, "a free delay uses its Time knob");
        setParam (p, "DELAY_NOTE", 1.0f);
        check (std::abs (p.getDelayTimeMs (delay) - 1000.0f) < 1.0f, "a quarter note at 60 BPM is one second");
        setParam (p, "TEMPO", 40.0f);
        check (std::abs (p.getDelayTimeMs (delay) - 1500.0f) < 1.0f, "...and slower tempos fit too");
        p.setPlayHead (&host);
        run (p, 1, sineInput (0.1f));
        check (p.isTempoFromHost() && std::abs (p.getDelayTimeMs (delay) - 666.7f) < 1.0f, "inside a DAW the delay follows its tempo");
        p.setPlayHead (nullptr);
        run (p, 1, sineInput (0.1f));
        check (! p.isTempoFromHost(), "...and the tapped tempo is back without it");

        // the long time really plays: an echo 1.5 s after an impulse
        makeTransparent (p);
        setParam (p, "DELAY_MIX", 100.0f);
        setParam (p, "DELAY_FB", 0.0f);
        addPedal (p, "DELAY");
        run (p, 20, [] (int, juce::AudioBuffer<float>&) {});
        auto out = run (p, 160, [] (int b, juce::AudioBuffer<float>& buf) { if (b == 0) { buf.setSample (0, 0, 0.1f); buf.setSample (1, 0, 0.1f); } });
        out.clear (0, 0, 24000);
        check (std::abs (peakIndex (out, 0) - 72000) < 100, "an echo of 1500 ms comes after 1500 ms (" + juce::String (peakIndex (out, 0) / 48.0, 1) + ")");
    }

    // stars
    {
        const auto folder = juce::File::createTempFile ("tini_stars");
        PresetManager m (folder);
        PresetManager::Preset mine;
        mine.name = "Mine";
        m.saveUserPreset (mine);
        check (m.get (m.listOrder().front()).name == "Mine", "own presets come first");
        m.setStarred (m.indexOf ("Funk Clean"), true);
        m.setStarred (m.indexOf ("Mine"), true);
        m.renameUserPreset (m.indexOf ("Mine"), "Renamed");
        PresetManager again (folder);
        check (again.isStarred (again.indexOf ("Funk Clean")) && again.isStarred (again.indexOf ("Renamed")), "stars are kept on disk and follow a rename");
        check (again.get (again.listOrder()[0]).name == "Funk Clean" && (int) again.listOrder().size() == again.size(), "starred presets lead the list, each listed once");
        again.deleteUserPreset (again.indexOf ("Renamed"));
        again.saveUserPreset (mine);
        check (! again.isStarred (again.indexOf ("Mine")), "a deleted preset takes its star along");
        folder.deleteRecursively();
    }

    // dropouts
    {
        DropoutWatch w;
        check (! w.update (7, 0.0) && ! w.update (8, 1000.0) && ! w.update (9, 2000.0), "one or two dropouts say nothing");
        check (w.update (10, 3000.0), "three within ten seconds warn");
        check (w.update (10, 15000.0) && ! w.update (10, 40000.0), "the warning goes away after a quiet while");
        check (! w.update (11, 50000.0) && ! w.update (12, 65000.0) && ! w.update (13, 80000.0), "dropouts far apart do not add up");
        check (! w.update (0, 81000.0), "a restarted device starts over");
    }

    // cab curve
    {
        auto at = [] (const CabResponse::Curve& c, float hz) { return c[(size_t) juce::roundToInt (CabResponse::unitOf (hz) * (float) (CabResponse::numPoints - 1))]; };
        const auto cab = CabResponse::ofBuiltInCab();
        check (at (cab, 2500.0f) > at (cab, 800.0f) + 2.0f && at (cab, 30.0f) < at (cab, 110.0f) - 10.0f && at (cab, 12000.0f) < at (cab, 2500.0f) - 30.0f,
               "the curve of the built-in cab has its presence bump and roll-offs");
        juce::AudioBuffer<float> flat (1, 1);
        flat.setSample (0, 0, 0.3f);
        const auto line = CabResponse::analyse (flat, 48000.0);
        check (std::abs (at (line, 50.0f)) < 0.1f && std::abs (at (line, 10000.0f)) < 0.1f, "a single click is a flat line at 0 dB");
    }
}

void renderUiSnapshots (const juce::File& dir, const juce::String& part);   // Tests/UiSnapshots.cpp
void renderScreenshots (const juce::File& dir);                              // Tests/Screenshots.cpp

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    Updates::isEnabled() = false;   // no network, and not the settings of the real app
    std::setvbuf (stdout, nullptr, _IONBF, 0);   // what was printed before a crash is not lost

    if (argc >= 3 && juce::String (argv[1]) == "--snapshots")
    {
        // the parts do not depend on each other: "graphs", "chain", "sound", "library" or "pages" runs one of them
        // ("rig" is the last four; each run needs its own folder)
        renderUiSnapshots (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]), argc >= 4 ? argv[3] : "");
        return 0;
    }

    if (argc >= 3 && juce::String (argv[1]) == "--screenshots")
    {
        renderScreenshots (juce::File::getCurrentWorkingDirectory().getChildFile (argv[2]));
        return 0;
    }

    // lists what is read from every .nam file under a folder, and how long that takes (reads only)
    if (argc >= 3 && juce::String (argv[1]) == "--metadata")
    {
        const auto files = juce::File (juce::String::fromUTF8 (argv[2])).findChildFiles (juce::File::findFiles, true, "*.nam");
        const double start = juce::Time::getMillisecondCounterHiRes();
        std::vector<NamMetadata::Info> infos;
        for (const auto& file : files)
            infos.push_back (NamMetadata::read (file));
        std::fprintf (stderr, "%d files in %.0f ms\n", files.size(), juce::Time::getMillisecondCounterHiRes() - start);
        for (int i = 0; i < files.size(); ++i)
        {
            const auto& info = infos[(size_t) i];
            const juce::StringArray fields { files[i].getFullPathName(), info.found ? "1" : "0", info.name, info.gearType, info.make, info.model, info.toneType };
            std::printf ("%s\n", fields.joinIntoString ("\t").toRawUTF8());
        }
        return 0;
    }

    testIrIsApplied();
    testBuiltInCab();
    testStateRoundTrip();
    testEqProcessesBothChannels();
    testCompressor();
    testAddOnPedals();
    testChainOrder();
    testNamCoreIsLinked();
    testNamModel();
    testNamA2();
    testPedalCopies();
    testPresets();
    testPresetEditing();
    testUpdates();
    testTuner();
    testRigGain();
    testCapturePedal();
    testNamMetadata();
    testMuteAndHistory();
    testGraphsAndTempo();

    std::printf ("\n%s\n", failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
