#pragma once

#include <JuceHeader.h>
#include "Crunch.h"
#include "DSP/StereoDelay.h"
#include "DSP/NamEngine.h"
#include "DSP/PitchDetector.h"
#include "DSP/SampleFifo.h"
#include "PedalCatalog.h"
#include "NamMetadata.h"
#include "PresetManager.h"
#include "SetupHistory.h"
#include "SavedValues.h"
#include "Updates.h"

//==============================================================================
/**
*/
class TiniAudioProcessor  : public juce::AudioProcessor, public SavedValues
{
public:
    //==============================================================================
    TiniAudioProcessor();
    ~TiniAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

   #ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
   #endif

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState apvts;

    /** Newer releases; one for all instances in the process. */
    juce::SharedResourcePointer<Updates> updates;

    // Block peaks (linear gain) for the UI meters. The UI reads them with exchange(0).
    std::atomic<float> inputPeak{ 0.0f };
    std::atomic<float> outputPeak{ 0.0f };

    /** Block peaks (linear) going into and out of a noise gate or a compressor, measured where it sits in the chain.
        The UI reads them with exchange(-1); -1 means no block came since. A bypassed pedal reports in = out. The
        Level knob of the compressor is not part of its out, so the difference is what it takes away. */
    struct PedalLevels { std::atomic<float> in { -1.0f }, out { -1.0f }; };
    std::array<PedalLevels, PedalCatalog::maxCopies> gateLevels, compLevels;

    /** The Sustain knob of the compressor (0..100) is its threshold: 0 to -40 dB. */
    static constexpr float compThresholdDb(float sustain) { return -0.4f * sustain; }

    //==============================================================================
    // Tempo for the delay: the host's if it has one, otherwise the TEMPO parameter (set by tapping).
    bool isTempoFromHost() const { return hostBpm.load() > 0.0f; }
    float getTempo() const { return isTempoFromHost() ? hostBpm.load() : tempoParam->load(); }

    /** Length of each choice of DELAY_NOTE in quarter notes; 0 = free, the Time knob decides. */
    static constexpr std::array<float, 4> noteBeats { 0.0f, 1.0f, 0.75f, 0.5f };
    static constexpr float minDelayMs = 40.0f, maxDelayMs = 2000.0f;

    /** The delay time that plays on a delay pedal (chain item), with the note and the tempo worked out. */
    float getDelayTimeMs(int item) const;

    void loadImpulseResponse(const juce::File& file);

    /** Goes back to the generated guitar cab (DefaultCab.h); `loadedIrFile` becomes empty. */
    void useBuiltInCab();

    //==============================================================================
    // Tuner. While the tuner page is open the UI switches it on: only then is the guitar input (channel
    // 1) copied into a lock-free FIFO that the UI reads, and the output can be muted. Nothing runs
    // while the tuner is closed.
    void setTunerActive(bool on);
    bool isTunerActive() const { return tunerSamples.isActive(); }
    void setTunerMute(bool on) { tunerMute.store(on); }
    bool isTunerMuted() const { return tunerMute.load(); }

    /** Whether the tuner opens with the output muted: on the first time, then whatever the user chose last. */
    bool getTunerMuteDefault() const { return tunerMuteDefault.load(); }
    void setTunerMuteDefault(bool on) { tunerMuteDefault.store(on); }

    /** Message thread: moves up to `maxSamples` of the newest input (oldest first) into `dest`. */
    int readTunerSamples(float* dest, int maxSamples) { return tunerSamples.read(dest, maxSamples); }

    /** What leaves the amp after its tone controls, for the graph of the Amp page (on only while that page shows). */
    SampleFifo ampSpectrum;

    // The tone controls of the amp: 0..10 is -15..+15 dB. The Amp page draws its curve from the same filters.
    static constexpr std::array<float, 3> toneHz { 250.0f, 1000.0f, 4000.0f };
    static constexpr float toneRangeDb = 15.0f;
    static float toneDb(float knob) { return juce::jmap(knob, 0.0f, 10.0f, -toneRangeDb, toneRangeDb); }
    using ToneFilters = std::array<juce::dsp::IIR::Coefficients<float>::Ptr, 3>;
    static juce::dsp::IIR::Coefficients<float>::Ptr makeToneFilter(int band, double sampleRate, float db);
    static ToneFilters makeToneFilters(double sampleRate, const std::array<float, 3>& knobs);

    //==========================================================================
    // Output mute of the standalone (never on by itself inside a DAW). The chain keeps running, so the
    // input meter and the tuner work; switching the output on again fades it in.
    void setOutputMuted(bool on) { outputMuted.store(on); }
    bool isOutputMuted() const { return outputMuted.load(); }

    /** Whether the standalone starts with the output muted. A setting of the session, on at first. */
    bool getStartMuted() const { return startMuted.load(); }

    /** Whether the three setup steps of the first start were finished or skipped. */
    bool isSetupDone() const { return setupDone.load(); }
    void setSetupDone(bool done) { setupDone.store(done); }
    void setStartMuted(bool on) { startMuted.store(on); }

    /** Reference pitch of the tuner (A4, 415..466 Hz). A setting of the session, not part of a preset. */
    float getTunerReferenceHz() const { return tunerReferenceHz.load(); }
    void setTunerReferenceHz(float hz) { tunerReferenceHz.store(juce::jlimit(415.0f, 466.0f, hz)); }

    /** Order of the pedals, the amp and the cab in the signal chain (item numbers, see PedalCatalog).
        Safe to call from the UI while audio is running. Items whose "added" switch is off are
        parked in the order and not processed. */
    PedalCatalog::ChainOrder getChainOrder() const;
    void setChainOrder(const PedalCatalog::ChainOrder& order);

    //==============================================================================
    // Presets (message thread only). Factory presets are also exposed to the host as programs.
    PresetManager presets;

    /** Applies preset `index` of `presets`: all parameters, the chain order and, if it has one, the IR. */
    bool loadPreset (int index);

    /** Saves the current pedals, settings, order and IR under `name` (overwrites a user preset of
        that name). Returns the preset's index, or -1 if the name is not allowed / writing failed. */
    int saveCurrentAsPreset (const juce::String& name);

    /** Renames / deletes one of the user's presets (factory presets cannot be changed). */
    juce::Result renamePreset (int index, const juce::String& newName);
    bool deletePreset (int index);

    /** Index in `presets` of the preset that was loaded last, or -1 for an untitled setup. */
    int getCurrentPresetIndex() const;

    std::optional<float> getSavedValue (const juce::String& parameterID) const override;

    /** True if something was changed since the current preset was loaded. */
    bool isPresetModified() const;

    /** Undo / redo and A/B. The UI polls it (see SetupHistory). */
    SetupHistory history;

    juce::File loadedIrFile; // last IR chosen by the user (message thread only)

    /** Neural Amp Modeler model of the amp slot. AMP_TYPE selects between it and the built-in amp;
        while no model is loaded (or it is still loading) the built-in amp is used. */
    NamEngine nam;
    void loadNamModel(const juce::File& file);   // background load, see nam.getStatus()
    void unloadNamModel();

    /** The NAM pedals' models: one engine per pedal copy (index = copy), each loaded on its own
        background thread. A copy without a loaded model passes the signal through. */
    std::array<NamEngine, PedalCatalog::namCopies> pedalNam;
    void loadPedalModel(int copy, const juce::File& file);
    void unloadPedalModel(int copy);

    /** What the library files say about themselves (gear type, make, tone type), read in the background. */
    NamMetadata::Cache metadata;

    juce::dsp::Convolution cabSimulator;
    juce::AudioFormatManager formatManager;
private:
    static void storePeakMax(std::atomic<float>& target, float value)
    {
        if (value > target.load(std::memory_order_relaxed))
            target.store(value, std::memory_order_relaxed);
    }

    void processPedal(int item, juce::AudioBuffer<float>& buffer, juce::dsp::ProcessContextReplacing<float>& context);
    bool isPedalActive(int item) const;
    void processAmp(juce::AudioBuffer<float>& buffer, juce::dsp::ProcessContextReplacing<float>& context);
    void processCab(juce::dsp::ProcessContextReplacing<float>& context);

    // The UI writes `chainOrder` under the lock; the audio thread copies it into `audioOrder`
    // with a try-lock once per block (it keeps the previous order if the UI holds the lock).
    juce::SpinLock chainLock;
    PedalCatalog::ChainOrder chainOrder = PedalCatalog::defaultOrder();
    PedalCatalog::ChainOrder audioOrder = PedalCatalog::defaultOrder();

    /** Cached parameter pointers of one pedal copy, so the audio thread never looks up ids by name. */
    struct PedalParams
    {
        std::atomic<float>* on = nullptr;
        std::atomic<float>* added = nullptr;
        std::atomic<float>* option = nullptr;              // nullptr = the pedal has none
        std::array<std::atomic<float>*, 4> knob {};
        float value (int i) const { return knob[(size_t) i]->load(); }
    };
    std::array<PedalParams, PedalCatalog::numItems> pedalParams;   // indexed by item (the slots of the amp and the cab stay empty)

    std::atomic<float>* ampTypeParam = nullptr;
    std::atomic<float>* namInParam = nullptr;
    std::atomic<float>* namOutParam = nullptr;
    std::atomic<float>* namNormParam = nullptr;
    std::atomic<float>* tempoParam = nullptr;
    std::atomic<float> hostBpm { 0.0f };           // 0 = the host gives no tempo
    std::atomic<float>* inGainParam = nullptr;
    std::atomic<float>* outGainParam = nullptr;
    float lastInGain = 1.0f, lastOutGain = 1.0f;   // linear gains of the previous block (audio thread)

    SetupHistory::Setup captureSetup();
    void applySetup(const SetupHistory::Setup& setup);

    std::atomic<bool> outputMuted { false }, startMuted { true }, setupDone { false };
    float muteGain = 1.0f;   // where the mute fade is (audio thread)

    std::atomic<float> tunerReferenceHz{ 440.0f };

    SampleFifo tunerSamples;
    std::atomic<bool> tunerMute { false }, tunerMuteDefault { true };

    juce::String currentPresetName; // empty = untitled
    int currentProgram = 0;         // factory preset last reported to the host

    using CabFilter = juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>>;
    CabFilter cabLowCut, cabHighCut;
    float lastLowCutHz = -1.0f, lastHighCutHz = -1.0f;

    //==============================================================================    
	juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    Crunch crunchEffect;

	// ProcessorDuplicator keeps one filter state per channel (a bare IIR::Filter is mono).
	using EqBand = juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>>;
	juce::dsp::ProcessorChain<EqBand, EqBand, EqBand> eqChain;
	std::array<float, 3> lastToneDb { 1000.0f, 1000.0f, 1000.0f };

    // One processor per pedal copy (index = copy). A pedal only runs while its "added" and "on"
    // parameters are true.
    static constexpr int copies = PedalCatalog::maxCopies;
    std::array<juce::dsp::Compressor<float>, copies> compressor;
    juce::AudioBuffer<float> compressorDry; // untouched copy for the blend knob (shared scratch)
    std::array<juce::dsp::WaveShaper<float>, copies> overdrive;
    std::array<juce::dsp::Gain<float>, copies> overdriveGain;

    std::array<juce::dsp::NoiseGate<float>, copies> noiseGate;
    std::array<juce::dsp::Gain<float>, copies> boost;
    std::array<juce::dsp::Chorus<float>, copies> chorus;
    std::array<StereoDelay, copies> delayFx;
    std::array<juce::dsp::Reverb, copies> reverb;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TiniAudioProcessor)
};
