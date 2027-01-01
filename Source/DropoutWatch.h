#pragma once

#include <juce_core/juce_core.h>
#include <deque>

/** Decides when the "audio is dropping out" warning shows. A single dropout happens (a device starts, another
    program wakes up) and says nothing; several close together mean the computer does not keep up. */
class DropoutWatch
{
public:
    static constexpr int dropoutsToWarn = 3;
    static constexpr double windowMs = 10000.0, calmMs = 15000.0;

    /** `total` is the number of dropouts the audio device has counted so far. Returns whether to warn. */
    bool update (int total, double nowMs)
    {
        if (lastTotal < 0 || total < lastTotal)   // the first look, or the device started over
        {
            reset();
            lastTotal = total;
            return false;
        }

        for (int i = juce::jmin (total - lastTotal, dropoutsToWarn); --i >= 0;)
            recent.push_back (nowMs);
        lastTotal = total;

        while (! recent.empty() && nowMs - recent.front() > windowMs)
            recent.pop_front();

        if ((int) recent.size() >= dropoutsToWarn)
            lastTrouble = nowMs;
        warning = lastTrouble >= 0.0 && nowMs - lastTrouble < calmMs;
        return warning;
    }

    bool isWarning() const { return warning; }

    /** Starts over: the next update only takes note of the count. */
    void reset()
    {
        recent.clear();
        lastTotal = -1;
        lastTrouble = -1.0;
        warning = false;
    }

private:
    std::deque<double> recent;
    int lastTotal = -1;
    double lastTrouble = -1.0;
    bool warning = false;
};
