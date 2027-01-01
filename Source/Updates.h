#pragma once

#include <juce_core/juce_core.h>
#include <atomic>

//==============================================================================
/** Looks for a newer release on GitHub once a day and installs it when the user asks for it.

    Looking is one request to GitHub's public release list; nothing about the user is sent. Installing downloads the
    setup program of the release, compares its SHA-256 with the one GitHub gives, and runs it. In the standalone the
    app closes as soon as Windows has the user's permission, and the setup opens it again. A DAW is never closed:
    the setup puts the new plug-in in place and the DAW loads it the next time it starts.

    All instances in one process share one of these (the processor holds a juce::SharedResourcePointer). Nothing is
    read or asked before the first checkIfDue(), so a DAW that only scans the plug-in causes no traffic. */
class Updates
{
public:
    struct Release
    {
        juce::String version, url, sha256;
        juce::int64 size = 0;

        bool isValid() const { return version.isNotEmpty(); }
    };

    enum class State { none, available, downloading, installing, installed, failed };

    struct Status
    {
        State state = State::none;
        juce::String version;       // of the release on offer
        int percent = 0;            // while downloading
        juce::String error;         // after a failure
        bool checked = false;       // GitHub answered since the app started, or within the last day
    };

    Updates() = default;
    ~Updates();

    /** Call now and then from the message thread: asks GitHub if the last answer is a day old. */
    void checkIfDue();

    /** Downloads and installs the release on offer. */
    void install();

    Status getStatus() const;

    bool isAutomatic();
    void setAutomatic (bool shouldCheck);

    //==========================================================================
    /** Reads GitHub's answer. Not valid if it holds no setup program for Windows that can be verified. */
    static Release parseRelease (const juce::String& json);

    /** "0.10.0" is newer than "0.9.1". Anything that is not numbers and dots is never newer. */
    static bool isNewer (const juce::String& candidate, const juce::String& current);

    /** The tests switch all of it off: no network, no settings file. */
    static std::atomic<bool>& isEnabled();

    /** For the tests: shows a status without doing anything. */
    void setStatus (const Status& newStatus);

private:
    void load();
    void check();
    void runInstall (const Release& release);
    void fail (const juce::String& message);
    bool stopped() const { return stopping.load(); }

    mutable juce::CriticalSection lock;      // status, offer, stream
    Status status;
    Release offer;
    juce::WebInputStream* stream = nullptr;  // the one being read, so that closing can interrupt it

    bool loaded = false, automatic = true;   // (message thread)
    std::atomic<juce::int64> nextCheck { 0 };
    std::atomic<bool> stopping { false };
    std::unique_ptr<juce::ThreadPool> pool;

    void start (std::function<void()> job);
    std::unique_ptr<juce::WebInputStream> open (const juce::String& url);
    void close (std::unique_ptr<juce::WebInputStream> finished);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Updates)
};
