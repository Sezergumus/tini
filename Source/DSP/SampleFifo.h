#pragma once

#include <JuceHeader.h>

/** Hands samples from the audio thread to the UI without a lock (the tuner, the spectrum of the Amp page). Nothing
    is copied while it is switched off. One writer, one reader. */
class SampleFifo
{
public:
    /** Message thread. Switching on starts from fresh samples. */
    void setActive (bool on)
    {
        if (on && ! active.load())
            while (fifo.getNumReady() > 0)
                fifo.finishedRead (fifo.getNumReady());
        active.store (on);
    }

    bool isActive() const { return active.load (std::memory_order_relaxed); }

    /** Audio thread. The newest samples are dropped while the UI is behind. */
    void push (const float* samples, int numSamples)
    {
        const int n = juce::jmin (numSamples, fifo.getFreeSpace());
        if (n <= 0)
            return;

        int start1, size1, start2, size2;
        fifo.prepareToWrite (n, start1, size1, start2, size2);
        if (size1 > 0) std::copy (samples, samples + size1, buffer.begin() + start1);
        if (size2 > 0) std::copy (samples + size1, samples + size1 + size2, buffer.begin() + start2);
        fifo.finishedWrite (size1 + size2);
    }

    /** Message thread: moves up to `maxSamples` (oldest first) into `dest`. */
    int read (float* dest, int maxSamples)
    {
        const int n = juce::jmin (maxSamples, fifo.getNumReady());
        if (n <= 0)
            return 0;

        int start1, size1, start2, size2;
        fifo.prepareToRead (n, start1, size1, start2, size2);
        if (size1 > 0) std::copy (buffer.begin() + start1, buffer.begin() + start1 + size1, dest);
        if (size2 > 0) std::copy (buffer.begin() + start2, buffer.begin() + start2 + size2, dest + size1);
        fifo.finishedRead (size1 + size2);
        return size1 + size2;
    }

private:
    static constexpr int size = 32768;
    juce::AbstractFifo fifo { size };
    std::vector<float> buffer = std::vector<float> ((size_t) size);   // on the heap: a processor may live on the stack
    std::atomic<bool> active { false };
};
