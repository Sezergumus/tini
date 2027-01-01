/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin processor.

  ==============================================================================
*/

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "LibraryPaths.h"
#include "DSP/DefaultCab.h"

//==============================================================================
TiniAudioProcessor::TiniAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
     : AudioProcessor (BusesProperties()
                     #if ! JucePlugin_IsMidiEffect
                      #if ! JucePlugin_IsSynth
                       .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                      #endif
                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                     #endif
	 ), apvts(*this, nullptr, "Parameters", createParameterLayout())
#endif
{
	formatManager.registerBasicFormats();
	useBuiltInCab();

    // Quiet from the very first block: a guitar next to the speakers must not howl at start-up.
    // setStateInformation switches the output on if the user turned "Start muted" off.
    outputMuted.store(wrapperType == wrapperType_Standalone);
    history.capture = [this] { return captureSetup(); };
    history.apply = [this] (const SetupHistory::Setup& setup) { applySetup(setup); };

    ampTypeParam = apvts.getRawParameterValue("AMP_TYPE");
    namInParam   = apvts.getRawParameterValue("NAM_IN");
    namOutParam  = apvts.getRawParameterValue("NAM_OUT");
    namNormParam = apvts.getRawParameterValue("NAM_NORM");
    tempoParam   = apvts.getRawParameterValue("TEMPO");
    inGainParam  = apvts.getRawParameterValue("IN_GAIN");
    outGainParam = apvts.getRawParameterValue("OUT_GAIN");

    for (int item = 0; item < PedalCatalog::numItems; ++item)
    {
        if (! PedalCatalog::isPedal(item))
            continue;

        auto& cache = pedalParams[(size_t) item];
        cache.on = apvts.getRawParameterValue(PedalCatalog::onId(item));

        cache.added = apvts.getRawParameterValue(PedalCatalog::addedId(item));
        if (const auto* option = PedalCatalog::pedalOf(item).optionID)
            cache.option = apvts.getRawParameterValue(PedalCatalog::suffixedId(option, PedalCatalog::copyOf(item)));

        const auto& knobs = PedalCatalog::pedalOf(item).knobs;
        for (size_t k = 0; k < knobs.size(); ++k)
            cache.knob[k] = apvts.getRawParameterValue(PedalCatalog::knobId(item, (int) k));
    }
}

TiniAudioProcessor::~TiniAudioProcessor()
{
}

//==============================================================================
const juce::String TiniAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool TiniAudioProcessor::acceptsMidi() const
{
   #if JucePlugin_WantsMidiInput
    return true;
   #else
    return false;
   #endif
}

bool TiniAudioProcessor::producesMidi() const
{
   #if JucePlugin_ProducesMidiOutput
    return true;
   #else
    return false;
   #endif
}

bool TiniAudioProcessor::isMidiEffect() const
{
   #if JucePlugin_IsMidiEffect
    return true;
   #else
    return false;
   #endif
}

double TiniAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

// The host sees the factory presets as its programs (the list of user presets can change while
// the host is reading it, so it stays out of here).
int TiniAudioProcessor::getNumPrograms()
{
    return juce::jmax (1, presets.getNumFactory());
}

int TiniAudioProcessor::getCurrentProgram()
{
    return currentProgram;
}

void TiniAudioProcessor::setCurrentProgram (int index)
{
    // Some hosts echo the current program back after restoring a session: that must not
    // throw away the restored settings.
    if (index != currentProgram && juce::isPositiveAndBelow (index, presets.getNumFactory()))
        loadPreset (index);
}

const juce::String TiniAudioProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, presets.getNumFactory()) ? presets.get (index).name : juce::String();
}

void TiniAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
}

//==============================================================================
void TiniAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
	muteGain = outputMuted.load() ? 0.0f : 1.0f;
	crunchEffect.prepare(sampleRate, samplesPerBlock);
	nam.prepare(sampleRate, samplesPerBlock);
	for (auto& engine : pedalNam)
		engine.prepare(sampleRate, samplesPerBlock);
   
	juce::dsp::ProcessSpec spec;
	spec.sampleRate = sampleRate;
	spec.maximumBlockSize = samplesPerBlock;
	spec.numChannels = getTotalNumOutputChannels();

	eqChain.prepare(spec);
	lastLowDb = lastMidDb = lastHighDb = 1000.0f; // force coefficient refresh

	cabSimulator.prepare(spec);
	cabLowCut.prepare(spec);
	cabHighCut.prepare(spec);
	lastLowCutHz = lastHighCutHz = -1.0f; // force coefficient refresh

	compressorDry.setSize((int)spec.numChannels, samplesPerBlock);

	for (size_t c = 0; c < (size_t) copies; ++c)
	{
		compressor[c].prepare(spec);
		compressor[c].setRatio(4.0f);
		compressor[c].setRelease(120.0f);

		overdrive[c].prepare(spec);
		overdriveGain[c].prepare(spec);
		// Tube overdrive using tanh function
		overdrive[c].functionToUse = [](float x) { return std::tanh(x); };

		noiseGate[c].prepare(spec);
		noiseGate[c].setRatio(10.0f);
		noiseGate[c].setAttack(1.0f);

		boost[c].prepare(spec);
		boost[c].setRampDurationSeconds(0.02);

		chorus[c].prepare(spec);
		chorus[c].setCentreDelay(7.0f);
		chorus[c].setFeedback(0.0f);

		delayFx[c].prepare(spec);
		reverb[c].prepare(spec);
	}
}

void TiniAudioProcessor::releaseResources()
{
    // When playback stops, you can use this as an opportunity to free up any
    // spare memory, etc.
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool TiniAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
  #if JucePlugin_IsMidiEffect
    juce::ignoreUnused (layouts);
    return true;
  #else
    // This is the place where you check if the layout is supported.
    // In this template code we only support mono or stereo.
    // Some plugin hosts, such as certain GarageBand versions, will only
    // load plugins that support stereo bus layouts.
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono()
     && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    // This checks if the input layout matches the output layout
   #if ! JucePlugin_IsSynth
    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;
   #endif

    return true;
  #endif
}
#endif

void TiniAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    auto totalNumInputChannels  = getTotalNumInputChannels();
    auto totalNumOutputChannels = getTotalNumOutputChannels();

	// 1. CLEAR BUFFER
    for (auto i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear (i, 0, buffer.getNumSamples());

    {
        float bpm = 0.0f;
        if (auto* playHead = getPlayHead())
            if (const auto position = playHead->getPosition())
                bpm = (float) position->getBpm().orFallback(0.0);
        hostBpm.store(bpm, std::memory_order_relaxed);
    }

    // Input gain comes first, so the input meter and the tuner see what really reaches the chain.
    // The gain is ramped over the block to avoid zipper noise while the slider moves.
    {
        const float target = juce::Decibels::decibelsToGain(inGainParam->load());
        if (target != lastInGain || target != 1.0f)
            buffer.applyGainRamp(0, buffer.getNumSamples(), lastInGain, target);
        lastInGain = target;
    }

	storePeakMax(inputPeak, buffer.getMagnitude(0, buffer.getNumSamples()));

    const bool tunerOn = tunerActive.load(std::memory_order_relaxed);
    if (tunerOn && buffer.getNumChannels() > 0)
        pushTunerSamples(buffer.getReadPointer(0), buffer.getNumSamples());

	// 2. JUCE DSP AUDIO BLOCK
    juce::dsp::AudioBlock<float> block(buffer);
    juce::dsp::ProcessContextReplacing<float> context(block);

    // 3. THE CHAIN: pedals, the amp and the cab, in the order the user arranged them
    {
        const juce::SpinLock::ScopedTryLockType lock(chainLock);
        if (lock.isLocked())
            audioOrder = chainOrder;
    }

    for (int item : audioOrder)
    {
        if (PedalCatalog::isAmp(item))
        {
            processAmp(buffer, context);
            continue;
        }
        if (PedalCatalog::isCab(item))
        {
            processCab(context);
            continue;
        }

        // a gate shows its level even while it is bypassed
        const bool measured = PedalCatalog::typeOf(item) == 0 && pedalParams[(size_t) item].added->load() > 0.5f;
        auto& levels = gateLevels[(size_t) (measured ? PedalCatalog::copyOf(item) : 0)];
        if (measured)
            storePeakMax(levels.in, buffer.getMagnitude(0, buffer.getNumSamples()));

        if (isPedalActive(item))
            processPedal(item, buffer, context);

        if (measured)
            storePeakMax(levels.out, buffer.getMagnitude(0, buffer.getNumSamples()));
    }

	auto currentMaster = apvts.getRawParameterValue("MASTER")->load();
	float masterGain = currentMaster / 10.0f;
	buffer.applyGain(masterGain);

    {
        const float target = juce::Decibels::decibelsToGain(outGainParam->load());
        if (target != lastOutGain || target != 1.0f)
            buffer.applyGainRamp(0, buffer.getNumSamples(), lastOutGain, target);
        lastOutGain = target;
    }

    // The mute closes within 10 ms and opens over 300 ms
    {
        const float target = outputMuted.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
        if (muteGain != 1.0f || target != 1.0f)
        {
            const float step = (float) buffer.getNumSamples() / ((float) getSampleRate() * (target > muteGain ? 0.3f : 0.01f));
            const float next = target > muteGain ? juce::jmin(target, muteGain + step) : juce::jmax(target, muteGain - step);
            buffer.applyGainRamp(0, buffer.getNumSamples(), muteGain, next);
            muteGain = next;
        }
    }

    if (tunerOn && tunerMute.load(std::memory_order_relaxed))
        buffer.clear();

	storePeakMax(outputPeak, buffer.getMagnitude(0, buffer.getNumSamples()));
}

//==============================================================================
bool TiniAudioProcessor::isPedalActive (int item) const
{
    const auto& cache = pedalParams[(size_t) item];
    return cache.on->load() > 0.5f && cache.added->load() > 0.5f;
}

float TiniAudioProcessor::getDelayTimeMs (int item) const
{
    const auto& params = pedalParams[(size_t) item];
    const float beats = noteBeats[(size_t) juce::jlimit(0, (int) noteBeats.size() - 1, juce::roundToInt(params.option->load()))];
    return beats > 0.0f ? juce::jlimit(minDelayMs, maxDelayMs, 60000.0f / getTempo() * beats) : params.value(0);
}

void TiniAudioProcessor::processPedal (int item, juce::AudioBuffer<float>& buffer,
                                                juce::dsp::ProcessContextReplacing<float>& context)
{
    const auto& params = pedalParams[(size_t) item];
    const auto c = (size_t) PedalCatalog::copyOf(item);

    switch (PedalCatalog::typeOf(item))
    {
    case 0: // Noise gate
        noiseGate[c].setThreshold(params.value(0));
        noiseGate[c].setRelease(params.value(1));
        noiseGate[c].process(context);
        break;

    case 1: // Compressor
    {
        const auto sustain = params.value(0);
        const auto attack = params.value(1);
        const auto blend = params.value(2) / 100.0f;
        const auto makeup = juce::Decibels::decibelsToGain(params.value(3));

        const int numCh = buffer.getNumChannels();
        const int numSamples = buffer.getNumSamples();

        // keep a dry copy for parallel compression (no reallocation once prepared)
        compressorDry.setSize(numCh, numSamples, false, false, true);
        for (int ch = 0; ch < numCh; ++ch)
            compressorDry.copyFrom(ch, 0, buffer, ch, 0, numSamples);

        compressor[c].setThreshold(juce::jmap(sustain, 0.0f, 100.0f, 0.0f, -40.0f));
        compressor[c].setAttack(attack);
        compressor[c].process(context);

        // blend wet/dry, then apply the output level
        buffer.applyGain(blend);
        for (int ch = 0; ch < numCh; ++ch)
            buffer.addFrom(ch, 0, compressorDry, ch, 0, numSamples, 1.0f - blend);
        buffer.applyGain(makeup);
        break;
    }

    case 2: // Boost
        boost[c].setGainDecibels(params.value(0));
        boost[c].process(context);
        break;

    case 3: // Overdrive
    {
        const auto odGain = params.value(0);
        const auto odLvl = params.value(2);
        overdriveGain[c].setGainLinear(juce::Decibels::decibelsToGain(odGain * 2.0f));
        const float odOutputMultiplier = juce::jmap(odLvl, 0.0f, 10.0f, 0.0f, 2.0f);

        overdriveGain[c].process(context);
        overdrive[c].process(context);
        buffer.applyGain(odOutputMultiplier);
        break;
    }

    case 4: // Chorus
        chorus[c].setRate(params.value(0));
        chorus[c].setDepth(params.value(1) / 100.0f);
        chorus[c].setMix(params.value(2) / 100.0f);
        chorus[c].process(context);
        break;

    case 5: // Delay
        delayFx[c].setParameters(getDelayTimeMs(item), params.value(1) / 100.0f, params.value(2) / 100.0f);
        delayFx[c].process(buffer);
        break;

    case 6: // Reverb
    {
        const float mix = params.value(2) / 100.0f;

        juce::dsp::Reverb::Parameters reverbParams;
        reverbParams.roomSize = params.value(0) / 100.0f;
        reverbParams.damping = params.value(1) / 100.0f;
        reverbParams.width = 1.0f;
        reverbParams.dryLevel = 0.5f;          // juce::Reverb scales dry by 2, so 0.5 = unity
        reverbParams.wetLevel = mix * 0.33f;   // wet is scaled by 3
        reverb[c].setParameters(reverbParams);
        reverb[c].process(context);
        break;
    }

    case 7: // NAM pedal: a Neural Amp Modeler model of a pedal (passes the signal through without one)
    {
        const float mix = params.value(2) / 100.0f;
        const bool blend = mix < 0.999f;
        const int numCh = buffer.getNumChannels();
        const int numSamples = buffer.getNumSamples();

        if (blend)
        {
            compressorDry.setSize(numCh, numSamples, false, false, true);
            for (int ch = 0; ch < numCh; ++ch)
                compressorDry.copyFrom(ch, 0, buffer, ch, 0, numSamples);
        }

        if (pedalNam[c].process(buffer, params.value(0), params.value(1), false) && blend)
        {
            buffer.applyGain(mix);
            for (int ch = 0; ch < numCh; ++ch)
                buffer.addFrom(ch, 0, compressorDry, ch, 0, numSamples, 1.0f - mix);
        }
        break;
    }

    default:
        jassertfalse;
        break;
    }
}

void TiniAudioProcessor::processAmp (juce::AudioBuffer<float>& buffer,
                                              juce::dsp::ProcessContextReplacing<float>& context)
{
    // Preamp: a Neural Amp Modeler model if one is selected and ready, otherwise the built-in amp
    const bool namUsed = ampTypeParam->load() > 0.5f
                      && nam.process(buffer, namInParam->load(), namOutParam->load(), namNormParam->load() > 0.5f);

    if (! namUsed)
    {
        crunchEffect.setDrive(apvts.getRawParameterValue("DRIVE")->load());
        crunchEffect.process(buffer);
    }

    // EQ
    const float lowDb  = juce::jmap(apvts.getRawParameterValue("LOW")->load(),  0.0f, 10.0f, -15.0f, 15.0f);
    const float midDb  = juce::jmap(apvts.getRawParameterValue("MID")->load(),  0.0f, 10.0f, -15.0f, 15.0f);
    const float highDb = juce::jmap(apvts.getRawParameterValue("HIGH")->load(), 0.0f, 10.0f, -15.0f, 15.0f);

    const auto sr = getSampleRate();

    if (lowDb != lastLowDb)
    {
        *eqChain.get<0>().state = *juce::dsp::IIR::Coefficients<float>::makeLowShelf(sr, 250.0f, 0.707f, juce::Decibels::decibelsToGain(lowDb));
        lastLowDb = lowDb;
    }
    if (midDb != lastMidDb)
    {
        *eqChain.get<1>().state = *juce::dsp::IIR::Coefficients<float>::makePeakFilter(sr, 1000.0f, 0.707f, juce::Decibels::decibelsToGain(midDb));
        lastMidDb = midDb;
    }
    if (highDb != lastHighDb)
    {
        *eqChain.get<2>().state = *juce::dsp::IIR::Coefficients<float>::makeHighShelf(sr, 4000.0f, 0.707f, juce::Decibels::decibelsToGain(highDb));
        lastHighDb = highDb;
    }

    eqChain.process(context);
}

void TiniAudioProcessor::processCab (juce::dsp::ProcessContextReplacing<float>& context)
{
    // Cab sim (IR) and its low / high cut. Coefficients are only rebuilt when the knob moves.
    cabSimulator.process(context);

    const auto sr = getSampleRate();
    const float lowHz = apvts.getRawParameterValue("CAB_LOWCUT")->load();
    const float highHz = juce::jmin(apvts.getRawParameterValue("CAB_HIGHCUT")->load(), (float)(sr * 0.49));

    if (lowHz != lastLowCutHz)
    {
        *cabLowCut.state = *juce::dsp::IIR::Coefficients<float>::makeHighPass(sr, lowHz);
        lastLowCutHz = lowHz;
    }
    if (highHz != lastHighCutHz)
    {
        *cabHighCut.state = *juce::dsp::IIR::Coefficients<float>::makeLowPass(sr, highHz);
        lastHighCutHz = highHz;
    }

    cabLowCut.process(context);
    cabHighCut.process(context);
}

//==============================================================================
PedalCatalog::ChainOrder TiniAudioProcessor::getChainOrder() const
{
    const juce::SpinLock::ScopedLockType lock(chainLock);
    return chainOrder;
}

void TiniAudioProcessor::setChainOrder (const PedalCatalog::ChainOrder& order)
{
    if (! PedalCatalog::isValidOrder(order))
        return;

    const juce::SpinLock::ScopedLockType lock(chainLock);
    chainOrder = order;
}

//==============================================================================
void TiniAudioProcessor::setTunerActive (bool on)
{
    if (on)
    {
        // start from fresh input: throw away what a previous tuner session left in the FIFO
        while (tunerFifo.getNumReady() > 0)
            tunerFifo.finishedRead(tunerFifo.getNumReady());
    }
    else
    {
        tunerMute.store(false);
    }

    tunerActive.store(on);
}

void TiniAudioProcessor::pushTunerSamples (const float* samples, int numSamples)
{
    const int n = juce::jmin(numSamples, tunerFifo.getFreeSpace());   // the newest samples are dropped when the UI is behind
    if (n <= 0)
        return;

    int start1, size1, start2, size2;
    tunerFifo.prepareToWrite(n, start1, size1, start2, size2);

    if (size1 > 0)
        std::copy(samples, samples + size1, tunerBuffer.begin() + start1);
    if (size2 > 0)
        std::copy(samples + size1, samples + size1 + size2, tunerBuffer.begin() + start2);

    tunerFifo.finishedWrite(size1 + size2);
}

int TiniAudioProcessor::readTunerSamples (float* dest, int maxSamples)
{
    const int n = juce::jmin(maxSamples, tunerFifo.getNumReady());
    if (n <= 0)
        return 0;

    int start1, size1, start2, size2;
    tunerFifo.prepareToRead(n, start1, size1, start2, size2);

    if (size1 > 0)
        std::copy(tunerBuffer.begin() + start1, tunerBuffer.begin() + start1 + size1, dest);
    if (size2 > 0)
        std::copy(tunerBuffer.begin() + start2, tunerBuffer.begin() + start2 + size2, dest + size1);

    tunerFifo.finishedRead(size1 + size2);
    return size1 + size2;
}

//==============================================================================
bool TiniAudioProcessor::loadPreset (int index)
{
    if (! juce::isPositiveAndBelow (index, presets.size()))
        return false;

    const auto preset = presets.get (index);   // copy: loading the IR etc. must not depend on the list staying put

    PresetManager::applyValues (preset, apvts);
    setChainOrder (preset.order);

    // a preset without an IR (or whose file is gone) uses the built-in cab
    if (juce::File (preset.irPath).existsAsFile())
        loadImpulseResponse (juce::File (preset.irPath));
    else
        useBuiltInCab();

    if (preset.namPath.isNotEmpty())
    {
        const auto namFile = FileLibrary::resolveSaved (juce::File (preset.namPath));
        if (namFile.existsAsFile())
            loadNamModel (namFile);
    }

    // every NAM pedal copy gets what the preset says: its model, or none
    for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
    {
        const auto& path = preset.capturePaths[(size_t) copy];
        const auto captureFile = path.isNotEmpty() ? FileLibrary::resolveSaved(juce::File(path)) : juce::File();

        if (captureFile.existsAsFile())
            loadPedalModel(copy, captureFile);
        else
            unloadPedalModel(copy);
    }

    currentPresetName = preset.name;
    if (index < presets.getNumFactory())
        currentProgram = index;

    return true;
}

SetupHistory::Setup TiniAudioProcessor::captureSetup()
{
    SetupHistory::Setup setup;
    setup.name = currentPresetName;
    setup.values = PresetManager::captureValues (apvts);
    setup.order = getChainOrder();
    setup.irPath = loadedIrFile.getFullPathName();
    setup.namPath = nam.getFile().getFullPathName();
    for (size_t copy = 0; copy < setup.capturePaths.size(); ++copy)
        setup.capturePaths[copy] = pedalNam[copy].getFile().getFullPathName();
    return setup;
}

void TiniAudioProcessor::applySetup (const SetupHistory::Setup& setup)
{
    // only what differs is touched: undoing a knob must not reload a model or the IR
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (const auto it = setup.values.find (r->paramID); it != setup.values.end())
                if (r->convertFrom0to1 (r->getValue()) != it->second)
                    r->setValueNotifyingHost (r->convertTo0to1 (it->second));

    setChainOrder (setup.order);

    if (loadedIrFile.getFullPathName() != setup.irPath)
    {
        const juce::File file (setup.irPath);
        if (file.existsAsFile())
            loadImpulseResponse (file);
        else
            useBuiltInCab();
    }

    if (nam.getFile().getFullPathName() != setup.namPath)
    {
        const juce::File file (setup.namPath);
        if (file.existsAsFile())
            loadNamModel (file);
        else
            unloadNamModel();
    }

    for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
    {
        const auto& path = setup.capturePaths[(size_t) copy];
        if (pedalNam[(size_t) copy].getFile().getFullPathName() == path)
            continue;

        const juce::File file (path);
        if (file.existsAsFile())
            loadPedalModel (copy, file);
        else
            unloadPedalModel (copy);
    }

    currentPresetName = setup.name;
}

int TiniAudioProcessor::saveCurrentAsPreset (const juce::String& name)
{
    PresetManager::Preset preset;
    preset.name = name;
    preset.values = PresetManager::captureValues (apvts);
    preset.order = getChainOrder();
    preset.irPath = loadedIrFile.existsAsFile() ? loadedIrFile.getFullPathName() : juce::String();
    preset.namPath = nam.getFile().existsAsFile() ? nam.getFile().getFullPathName() : juce::String();
    for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
    {
        const auto file = pedalNam[(size_t) copy].getFile();
        preset.capturePaths[(size_t) copy] = file.existsAsFile() ? file.getFullPathName() : juce::String();
    }

    const int index = presets.saveUserPreset (std::move (preset));
    if (index >= 0)
        currentPresetName = presets.get (index).name;

    return index;
}

juce::Result TiniAudioProcessor::renamePreset (int index, const juce::String& newName)
{
    if (! juce::isPositiveAndBelow (index, presets.size()))
        return juce::Result::fail ("No such preset");

    const bool wasCurrent = index == getCurrentPresetIndex();
    auto result = presets.renameUserPreset (index, newName);

    if (result.wasOk() && wasCurrent)
        currentPresetName = newName.trim();

    return result;
}

bool TiniAudioProcessor::deletePreset (int index)
{
    if (! juce::isPositiveAndBelow (index, presets.size()))
        return false;

    const bool wasCurrent = index == getCurrentPresetIndex();
    const bool ok = presets.deleteUserPreset (index);

    if (ok && wasCurrent)
        currentPresetName = {};   // the settings stay, they are just untitled now

    return ok;
}

int TiniAudioProcessor::getCurrentPresetIndex() const
{
    return currentPresetName.isEmpty() ? -1 : presets.indexOf (currentPresetName);
}

bool TiniAudioProcessor::isPresetModified() const
{
    const int index = getCurrentPresetIndex();
    if (index < 0)   // untitled: a fresh start has nothing worth saving yet
        return loadedIrFile != juce::File() || nam.getFile() != juce::File()
            || ! PresetManager::matches (presets.get (0), apvts, getChainOrder());

    return ! PresetManager::matches (presets.get (index), apvts, getChainOrder());
}

//==============================================================================
bool TiniAudioProcessor::hasEditor() const
{
    return true; // (change this to false if you choose to not supply an editor)
}

juce::AudioProcessorEditor* TiniAudioProcessor::createEditor()
{
    return new TiniAudioProcessorEditor (*this);
}

//==============================================================================
void TiniAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // Parameters plus the path of the loaded IR, stored as XML.
    auto state = apvts.copyState();
    state.setProperty("irPath", loadedIrFile.getFullPathName(), nullptr);
    state.setProperty("namPath", nam.getFile().getFullPathName(), nullptr);
    for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
        state.setProperty("capturePath" + juce::String(copy), pedalNam[(size_t) copy].getFile().getFullPathName(), nullptr);
    state.setProperty("chain", PedalCatalog::orderToString(getChainOrder()), nullptr);
    state.setProperty("presetName", currentPresetName, nullptr);
    state.setProperty("tunerRef", getTunerReferenceHz(), nullptr);
    state.setProperty("tunerMuteOn", getTunerMuteDefault(), nullptr);
    state.setProperty("startMuted", getStartMuted(), nullptr);
    state.setProperty("setupDone", isSetupDone(), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void TiniAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary(data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName(apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml(*xml);

    // The first compressor and overdrive could not be removed once: sessions from then have them in the chain.
    for (const auto* id : { "COMP_ADDED", "OD_ADDED" })
        if (! state.getChildWithProperty("id", id).isValid())
            state.appendChild({ "PARAM", { { "id", id }, { "value", 1.0f } } }, nullptr);

    apvts.replaceState(state);

    // Pedal / amp order (older sessions have none: keep the default)
    auto order = PedalCatalog::defaultOrder();
    if (state.hasProperty("chain"))
        PedalCatalog::orderFromString(state.getProperty("chain").toString(), order);
    else if (state.hasProperty("chainOrder"))   // sessions saved by version 1
        PedalCatalog::orderFromLegacy((juce::uint32)(int) state.getProperty("chainOrder"), order);
    setChainOrder(order);

    setTunerReferenceHz(state.hasProperty("tunerRef") ? (float) (double) state.getProperty("tunerRef") : 440.0f);
    setTunerMuteDefault(state.hasProperty("tunerMuteOn") ? (bool) state.getProperty("tunerMuteOn") : true);

    setStartMuted((bool) state.getProperty("startMuted", true));
    setSetupDone((bool) state.getProperty("setupDone", true));   // whoever has a session from before is set up
    if (wrapperType == wrapperType_Standalone && ! getStartMuted())
        setOutputMuted(false);

    history.reset();

    // Which preset the session was based on (the values above stay as saved, edits included)
    currentPresetName = state.getProperty("presetName").toString();
    const int restored = presets.indexOf(currentPresetName);
    if (restored >= 0 && restored < presets.getNumFactory())
        currentProgram = restored;

    // The IR itself is not embedded: reload it if the file is still there.
    const juce::File irFile(state.getProperty("irPath").toString());
    if (irFile.existsAsFile())
        loadImpulseResponse(irFile);
    else
        useBuiltInCab();

    // (a path from an older version may point into the old "Models" folder, now "Amps")
    const juce::File namFile = FileLibrary::resolveSaved(juce::File(state.getProperty("namPath").toString()));
    if (namFile.existsAsFile())
        loadNamModel(namFile);
    else
        unloadNamModel();

    for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
    {
        const juce::File captureFile = FileLibrary::resolveSaved(juce::File(state.getProperty("capturePath" + juce::String(copy)).toString()));
        if (captureFile.existsAsFile())
            loadPedalModel(copy, captureFile);
        else
            unloadPedalModel(copy);
    }
}

//==============================================================================
// This creates new instances of the plugin..
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TiniAudioProcessor();
}

juce::AudioProcessorValueTreeState::ParameterLayout TiniAudioProcessor::createParameterLayout() {
	std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterFloat>("DRIVE", "Drive", 1.0f, 100.0f, 50.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("LOW", "Low", 0.0f, 10.0f, 5.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("MID", "Mid", 0.0f, 10.0f, 5.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("HIGH", "High", 0.0f, 10.0f, 5.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("MASTER", "Master", 0.0f, 10.0f, 5.0f));

    // Amp slot: built-in amp or a Neural Amp Modeler model
    params.push_back(std::make_unique<juce::AudioParameterChoice>("AMP_TYPE", "Amp Type", juce::StringArray { "Built-in", "NAM" }, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("NAM_IN", "NAM Input", -24.0f, 24.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("NAM_OUT", "NAM Output", -24.0f, 24.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>("NAM_NORM", "NAM Normalise", true));

    // Pedals. Every built-in pedal type exists maxCopies times, the NAM pedal namCopies times; copy 0
    // keeps the plain ids, the others get a "_2", "_3" suffix (see PedalCatalog::suffixedId). *_ADDED
    // says whether a copy is in the chain (set from the UI); a new chain starts with the first compressor
    // and overdrive in it.
    for (int copy = 0; copy < PedalCatalog::namCopies; ++copy)
    {
        auto id   = [copy](const juce::String& base) { return PedalCatalog::suffixedId(base, copy); };
        auto name = [copy](const juce::String& n) { return copy == 0 ? n : n + " " + juce::String(copy + 1); };

        auto addFloat = [&](const juce::String& base, const juce::String& n, float lo, float hi, float def, float skew = 1.0f)
        {
            params.push_back(std::make_unique<juce::AudioParameterFloat>(id(base), name(n),
                juce::NormalisableRange<float>(lo, hi, 0.0f, skew), def));
        };
        auto addSwitches = [&](const juce::String& base, const juce::String& n, bool startsInChain)
        {
            params.push_back(std::make_unique<juce::AudioParameterBool>(
                juce::ParameterID(id(base + "_ADDED"), 1), name(n) + " In Chain", startsInChain && copy == 0,
                juce::AudioParameterBoolAttributes().withAutomatable(false)));
            params.push_back(std::make_unique<juce::AudioParameterBool>(id(base + "_ON"), name(n) + " On", true));
        };

        if (copy < PedalCatalog::maxCopies)
        {
            addSwitches("GATE", "Gate", false);
            addFloat("GATE_THRESH", "Gate Threshold", -80.0f, -20.0f, -55.0f);
            addFloat("GATE_REL", "Gate Release", 10.0f, 500.0f, 120.0f, 0.5f);

            addSwitches("COMP", "Compressor", true);
            addFloat("COMP_SUST", "Sustain", 0.0f, 100.0f, 50.0f);
            addFloat("COMP_ATT", "Attack", 0.0f, 100.0f, 10.0f);
            addFloat("COMP_MIX", "Blend", 0.0f, 100.0f, 100.0f);
            addFloat("COMP_LVL", "Level", -12.0f, 12.0f, 0.0f);

            addSwitches("BOOST", "Boost", false);
            addFloat("BOOST_GAIN", "Boost Gain", 0.0f, 24.0f, 6.0f);

            addSwitches("OD", "Overdrive", true);
            addFloat("OD_GAIN", "Gain", 0.0f, 10.0f, 3.0f);
            addFloat("OD_TONE", "Tone", 0.0f, 10.0f, 5.0f);
            addFloat("OD_LVL", "Level", 0.0f, 10.0f, 5.0f);

            addSwitches("CHORUS", "Chorus", false);
            addFloat("CHORUS_RATE", "Chorus Rate", 0.1f, 8.0f, 1.2f, 0.5f);
            addFloat("CHORUS_DEPTH", "Chorus Depth", 0.0f, 100.0f, 40.0f);
            addFloat("CHORUS_MIX", "Chorus Mix", 0.0f, 100.0f, 50.0f);

            addSwitches("DELAY", "Delay", false);
            addFloat("DELAY_TIME", "Delay Time", minDelayMs, maxDelayMs, 380.0f, 0.5f);
            params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID(id("DELAY_NOTE"), 1),
                name("Delay Note"), juce::StringArray { "Free", "1/4", "1/8 dotted", "1/8" }, 0));
            addFloat("DELAY_FB", "Delay Feedback", 0.0f, 90.0f, 35.0f);
            addFloat("DELAY_MIX", "Delay Mix", 0.0f, 100.0f, 30.0f);

            addSwitches("REVERB", "Reverb", false);
            addFloat("REVERB_SIZE", "Reverb Size", 0.0f, 100.0f, 50.0f);
            addFloat("REVERB_DAMP", "Reverb Damping", 0.0f, 100.0f, 50.0f);
            addFloat("REVERB_MIX", "Reverb Mix", 0.0f, 100.0f, 25.0f);
        }   // built-in pedals

        addSwitches("CAP", "NAM Pedal", false);
        addFloat("CAP_IN", "NAM Pedal Input", -24.0f, 24.0f, 0.0f);
        addFloat("CAP_OUT", "NAM Pedal Output", -24.0f, 24.0f, 0.0f);
        addFloat("CAP_MIX", "NAM Pedal Mix", 0.0f, 100.0f, 100.0f);
    }

    // Used by delays that are set to a note when the host gives no tempo
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("TEMPO", 1), "Tempo",
        juce::NormalisableRange<float>(40.0f, 240.0f, 1.0f), 120.0f));

    // Cab filters (defaults are fully open, i.e. transparent)
    params.push_back(std::make_unique<juce::AudioParameterFloat>("CAB_LOWCUT", "Cab Low Cut",
        juce::NormalisableRange<float>(20.0f, 300.0f, 1.0f, 0.5f), 20.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>("CAB_HIGHCUT", "Cab High Cut",
        juce::NormalisableRange<float>(4000.0f, 20000.0f, 10.0f, 0.5f), 20000.0f));

    // Rig levels (footer sliders): they match the guitar and the interface to the rig, so they belong
    // to the setup, not to a tone. Presets leave them alone (see PresetManager::isRigSetting).
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("IN_GAIN", 1), "Input Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID("OUT_GAIN", 1), "Output Gain",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f), 0.0f));

    return { params.begin(), params.end() };
}

void TiniAudioProcessor::loadNamModel(const juce::File& file)
{
    if (file.existsAsFile())
        nam.loadModel(file);
}

void TiniAudioProcessor::loadPedalModel(int copy, const juce::File& file)
{
    if (juce::isPositiveAndBelow(copy, PedalCatalog::namCopies) && file.existsAsFile())
        pedalNam[(size_t) copy].loadModel(file);
}

void TiniAudioProcessor::unloadPedalModel(int copy)
{
    if (juce::isPositiveAndBelow(copy, PedalCatalog::namCopies))
        pedalNam[(size_t) copy].unload();
}

void TiniAudioProcessor::unloadNamModel()
{
    nam.unload();
}

void TiniAudioProcessor::loadImpulseResponse(const juce::File& file) {
	if (file.existsAsFile()) {
		cabSimulator.loadImpulseResponse(file, juce::dsp::Convolution::Stereo::yes, juce::dsp::Convolution::Trim::yes, 0, juce::dsp::Convolution::Normalise::yes);
		loadedIrFile = file;
	}
}

void TiniAudioProcessor::useBuiltInCab()
{
	// The convolution engine converts the 48 kHz buffer to the host rate itself.
	cabSimulator.loadImpulseResponse(DefaultCab::makeBuffer(), DefaultCab::sampleRate, juce::dsp::Convolution::Stereo::no,
	                                 juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::yes);
	loadedIrFile = juce::File();
}