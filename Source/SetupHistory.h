#pragma once

#include <JuceHeader.h>
#include "PresetManager.h"

/** Undo / redo and the A/B compare. A step is a whole setup: every tone parameter, the chain order, the
    cab IR and the models, the same things a preset holds.

    The UI calls poll() a few times per second. A change becomes one step once it has settled, so a knob
    drag, a preset load or adding a pedal is a single undo. A and B each have their own history: undo
    never jumps from one to the other. Message thread only, except reset(). */
class SetupHistory
{
public:
    using Setup = PresetManager::Preset;

    std::function<Setup()> capture;              // the setup that plays now
    std::function<void (const Setup&)> apply;    // makes a setup play

    /** Forgets everything; the next poll starts from what plays then (a session was restored).
        May be called from any thread. */
    void reset() { resetRequested.store (true); }

    void poll (bool mouseIsDown)
    {
        if (startIfNeeded())
            return;

        auto live = capture();
        auto& slot = slots[(size_t) active];

        if (same (live, slot.current))
        {
            slot.current.name = live.name;   // saving or renaming a preset is not a step
            pending = false;
            return;
        }

        if (! pending || ! same (live, lastSeen))
        {
            pending = true;
            settledPolls = 0;
            lastSeen = std::move (live);
            return;
        }

        if (++settledPolls >= pollsToSettle && ! mouseIsDown)
            commit (std::move (live));
    }

    bool canUndo() const { return pending || ! slots[(size_t) active].past.empty(); }
    bool canRedo() const { return ! pending && ! slots[(size_t) active].future.empty(); }

    void undo() { move (slots[(size_t) active].past, slots[(size_t) active].future); }
    void redo() { move (slots[(size_t) active].future, slots[(size_t) active].past); }

    /** 0 = A, 1 = B. */
    int getActiveSlot() const { return active; }

    /** Switches to A or B. The first time, B starts as a copy of what plays now. */
    void switchTo (int newSlot)
    {
        if (newSlot == active || ! juce::isPositiveAndBelow (newSlot, (int) slots.size()))
            return;

        startIfNeeded();
        flush();

        const auto playing = slots[(size_t) active].current;
        active = newSlot;
        auto& slot = slots[(size_t) active];

        if (! slot.used)
        {
            slot.used = true;
            slot.current = playing;
            return;
        }

        apply (slot.current);
        slot.current = capture();
    }

private:
    struct Slot
    {
        bool used = false;
        Setup current;
        std::vector<Setup> past, future;
    };

    static constexpr int pollsToSettle = 3;
    static constexpr size_t maxSteps = 100;

    static bool same (const Setup& a, const Setup& b)
    {
        return a.values == b.values && a.order == b.order && a.irPath == b.irPath
            && a.namPath == b.namPath && a.capturePaths == b.capturePaths;
    }

    bool startIfNeeded()
    {
        if (! resetRequested.exchange (false))
            return false;

        slots = {};
        active = 0;
        pending = false;
        slots[0].used = true;
        slots[0].current = capture();
        return true;
    }

    void commit (Setup&& live)
    {
        auto& slot = slots[(size_t) active];
        slot.past.push_back (std::move (slot.current));
        if (slot.past.size() > maxSteps)
            slot.past.erase (slot.past.begin());
        slot.current = std::move (live);
        slot.future.clear();
        pending = false;
    }

    /** Takes in a change that has not settled yet. */
    void flush()
    {
        auto live = capture();
        if (! same (live, slots[(size_t) active].current))
            commit (std::move (live));
        pending = false;
    }

    void move (std::vector<Setup>& from, std::vector<Setup>& to)
    {
        if (startIfNeeded())
            return;

        flush();
        if (from.empty())
            return;

        auto& slot = slots[(size_t) active];
        to.push_back (std::move (slot.current));
        const auto target = std::move (from.back());
        from.pop_back();

        apply (target);
        slot.current = capture();   // what really plays: a model file may be gone by now
    }

    std::array<Slot, 2> slots;
    int active = 0;
    bool pending = false;
    int settledPolls = 0;
    Setup lastSeen;
    std::atomic<bool> resetRequested { true };
};
