#include "Updates.h"
#include "StandaloneHooks.h"

#include <juce_cryptography/juce_cryptography.h>
#include <juce_data_structures/juce_data_structures.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <sddl.h>
 #include <objbase.h>
#endif

// Both can be pointed at a local server to try an update without a release (see CMakeLists.txt).
#ifndef TINI_UPDATE_FEED
 #define TINI_UPDATE_FEED "https://api.github.com/repos/Sezergumus/tini/releases/latest"
#endif
#ifndef TINI_UPDATE_DOWNLOADS
 #define TINI_UPDATE_DOWNLOADS "https://github.com/Sezergumus/tini/releases/download/"
#endif

namespace
{
    constexpr juce::int64 maxSetupSize = 200 * 1024 * 1024;
    constexpr juce::int64 hourMs = 60 * 60 * 1000;

    /** Opened for each use: several instances (the app, a DAW) may share the file. */
    std::unique_ptr<juce::PropertiesFile> openSettings()
    {
        static juce::InterProcessLock fileLock ("TiniUpdatesSettings");
        juce::PropertiesFile::Options options;
        options.applicationName = "Updates";
        options.folderName = "Tini";
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
        options.millisecondsBeforeSaving = -1;
        options.processLock = &fileLock;
        return std::make_unique<juce::PropertiesFile> (options);
    }

    juce::File downloadsFolder() { return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("TiniUpdate"); }

    juce::String sha256Of (const juce::File& file)
    {
        juce::FileInputStream in (file);
        return in.openedOk() ? juce::SHA256 (in).toHexString() : juce::String();
    }
}

//==============================================================================
std::atomic<bool>& Updates::isEnabled()
{
    static std::atomic<bool> enabled { true };
    return enabled;
}

Updates::~Updates()
{
    stopping = true;
    {
        const juce::ScopedLock sl (lock);
        if (stream != nullptr)
            stream->cancel();
    }
    if (pool != nullptr)
        pool->removeAllJobs (true, 15000);
}

Updates::Status Updates::getStatus() const
{
    const juce::ScopedLock sl (lock);
    return status;
}

void Updates::setStatus (const Status& newStatus)
{
    const juce::ScopedLock sl (lock);
    status = newStatus;
}

void Updates::fail (const juce::String& message)
{
    const juce::ScopedLock sl (lock);
    status.state = State::failed;
    status.error = message;
}

//==============================================================================
bool Updates::isNewer (const juce::String& candidate, const juce::String& current)
{
    if (candidate.isEmpty() || ! candidate.containsOnly ("0123456789."))
        return false;

    const auto a = juce::StringArray::fromTokens (candidate, ".", {}), b = juce::StringArray::fromTokens (current, ".", {});
    for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
        if (const int x = a[i].getIntValue(), y = b[i].getIntValue(); x != y)
            return x > y;
    return false;
}

Updates::Release Updates::parseRelease (const juce::String& json)
{
    const auto root = juce::JSON::parse (json);
    if (! root.isObject() || (bool) root["draft"] || (bool) root["prerelease"])
        return {};

    Release release;
    release.version = root["tag_name"].toString().trimCharactersAtStart ("v");
    if (release.version.isEmpty() || ! release.version.containsOnly ("0123456789."))
        return {};

    if (const auto* assets = root["assets"].getArray())
        for (const auto& asset : *assets)
        {
            if (asset["name"].toString() != "Tini-" + release.version + "-Setup.exe")
                continue;

            release.url = asset["browser_download_url"].toString();
            release.size = (juce::int64) asset["size"];
            const auto digest = asset["digest"].toString().toLowerCase();
            release.sha256 = digest.fromFirstOccurrenceOf ("sha256:", false, false);

            if (release.url.startsWith (TINI_UPDATE_DOWNLOADS) && release.size > 0 && release.size <= maxSetupSize
                && release.sha256.length() == 64 && release.sha256.containsOnly ("0123456789abcdef"))
                return release;
        }

    return {};
}

//==============================================================================
void Updates::load()
{
    if (loaded || ! isEnabled())
        return;
    loaded = true;

    const auto settings = openSettings();
    automatic = settings->getBoolValue ("automatic", true);

    const auto last = settings->getValue ("lastCheck").getLargeIntValue();
    const auto now = juce::Time::currentTimeMillis();
    nextCheck = last <= now ? last + 24 * hourMs : 0;   // (a clock that was wrong once does not stop the checks)

    // what the last answer said is still true, so the notice is there at once
    Release known { settings->getValue ("version"), settings->getValue ("url"), settings->getValue ("sha256"),
                    settings->getValue ("size").getLargeIntValue() };
    const juce::ScopedLock sl (lock);
    status.checked = nextCheck > now;
    if (automatic && isNewer (known.version, JucePlugin_VersionString) && known.url.startsWith (TINI_UPDATE_DOWNLOADS))
    {
        offer = known;
        status.state = State::available;
        status.version = known.version;
    }
}

bool Updates::isAutomatic()
{
    load();
    return automatic;
}

void Updates::setAutomatic (bool shouldCheck)
{
    load();
    automatic = shouldCheck;
    if (! isEnabled())
        return;

    openSettings()->setValue ("automatic", shouldCheck);   // (saved when it goes out of scope)
    if (shouldCheck)
    {
        nextCheck = 0;
        checkIfDue();
    }
    else
    {
        const juce::ScopedLock sl (lock);
        if (status.state == State::available || status.state == State::failed)
            status = {};
    }
}

void Updates::checkIfDue()
{
    load();
    if (! isEnabled() || ! automatic || juce::Time::currentTimeMillis() < nextCheck)
        return;

    const auto state = getStatus().state;
    if (state != State::none && state != State::available)
        return;

    nextCheck = juce::Time::currentTimeMillis() + hourMs;   // after a failure: again in an hour
    start ([this] { check(); });
}

/** One job after the other. */
void Updates::start (std::function<void()> job)
{
    if (pool == nullptr)
        pool = std::make_unique<juce::ThreadPool> (1);
    pool->addJob (std::move (job));
}

std::unique_ptr<juce::WebInputStream> Updates::open (const juce::String& url)
{
    auto opened = std::make_unique<juce::WebInputStream> (juce::URL (url), false);
    opened->withConnectionTimeout (10000).withNumRedirectsToFollow (5);
    {
        const juce::ScopedLock sl (lock);
        stream = opened.get();
    }
    if (stopped() || ! opened->connect (nullptr) || opened->getStatusCode() != 200)
    {
        close (std::move (opened));
        return nullptr;
    }
    return opened;
}

void Updates::close (std::unique_ptr<juce::WebInputStream> finished)
{
    const juce::ScopedLock sl (lock);
    stream = nullptr;
    finished.reset();
}

void Updates::check()
{
    auto in = open (TINI_UPDATE_FEED);
    if (in == nullptr)
        return;
    juce::MemoryOutputStream answer;
    answer.writeFromInputStream (*in, 1024 * 1024);
    close (std::move (in));
    if (stopped() || ! juce::JSON::parse (answer.toUTF8()).isObject())
        return;

    const auto release = parseRelease (answer.toUTF8());
    const bool newer = isNewer (release.version, JucePlugin_VersionString);
    const auto now = juce::Time::currentTimeMillis();
    nextCheck = now + 24 * hourMs;

    {
        const auto settings = openSettings();
        settings->setValue ("lastCheck", juce::String (now));
        settings->setValue ("version", newer ? release.version : juce::String());
        settings->setValue ("url", newer ? release.url : juce::String());
        settings->setValue ("sha256", newer ? release.sha256 : juce::String());
        settings->setValue ("size", juce::String (newer ? release.size : 0));
    }

    const juce::ScopedLock sl (lock);
    if (status.state != State::none && status.state != State::available)
        return;   // an update was started meanwhile
    offer = newer ? release : Release();
    status = {};
    status.checked = true;
    status.version = offer.version;
    status.state = newer ? State::available : State::none;
}

//==============================================================================
void Updates::install()
{
    if (! isEnabled())
        return;

    Release release;
    {
        const juce::ScopedLock sl (lock);
        if (! offer.isValid() || (status.state != State::available && status.state != State::failed))
            return;   // nothing to install, or on its way already
        release = offer;
        status.state = State::downloading;
        status.percent = 0;
        status.error = {};
    }
    start ([this, release] { runInstall (release); });
}

void Updates::runInstall (const Release& release)
{
    auto setState = [this] (State state)
    {
        const juce::ScopedLock sl (lock);
        status.state = state;
        status.error = {};
    };

    // what earlier updates left behind (one that is still running cannot be deleted and stays)
    for (const auto& old : downloadsFolder().findChildFiles (juce::File::findFilesAndDirectories, false))
        old.deleteRecursively();

    const auto folder = downloadsFolder().getChildFile (juce::Uuid().toString());
    const auto setup = folder.getChildFile ("Tini-" + release.version + "-Setup.exe");
    if (folder.createDirectory().failed())
        return fail ("The download could not be saved.");

    auto in = open (release.url);
    if (in == nullptr)
        return fail ("The download did not start. Check your internet connection.");

    {
        juce::FileOutputStream out (setup);
        juce::HeapBlock<char> buffer (65536);
        juce::int64 done = 0;
        bool written = out.openedOk();
        while (written && ! stopped() && done <= release.size)
        {
            const int got = in->read (buffer, 65536);
            if (got <= 0)
                break;
            written = out.write (buffer, (size_t) got);
            done += got;
            const juce::ScopedLock sl (lock);
            status.percent = (int) juce::jmin<juce::int64> (100, done * 100 / release.size);
        }
        out.flush();
        close (std::move (in));

        if (stopped())
            return;
        if (! written || out.getStatus().failed())
            return fail ("The download could not be saved.");
        if (done != release.size)
            return fail ("The download was interrupted.");
    }

    if (sha256Of (setup) != release.sha256)
    {
        folder.deleteRecursively();
        return fail ("The download is damaged, so it was not installed.");
    }

    setState (State::installing);

   #if JUCE_WINDOWS
    const bool standalone = StandaloneHooks::controller().available();
    const auto pid = juce::String ((juce::int64) GetCurrentProcessId());
    const auto eventName = "Local\\TiniUpdate-" + pid + "-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt());

    // The setup sets this event once it has the user's permission. It may run as another user (an administrator who
    // typed a password), so administrators may open the event too.
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW (L"D:(A;;GA;;;OW)(A;;GA;;;BA)", SDDL_REVISION_1, &descriptor, nullptr);
    SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), descriptor, FALSE };
    const HANDLE allowed = CreateEventW (&attributes, TRUE, FALSE, eventName.toWideCharPointer());
    LocalFree (descriptor);
    if (allowed == nullptr)
        return fail ("The installer could not be started.");

    juce::String parameters = "/SILENT /SUPPRESSMSGBOXES /NORESTART /UPDATEEVENT=" + eventName;
    // a copy that was installed for this user only (setup /CURRENTUSER) stays that way
    if (juce::File::getSpecialLocation (juce::File::currentExecutableFile)
            .isAChildOf (juce::File::getSpecialLocation (juce::File::windowsLocalAppData)))
        parameters << " /CURRENTUSER";
    if (standalone)
        parameters << " /WAITPID=" << pid << " /RELAUNCH=1";

    const bool com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    SHELLEXECUTEINFOW info {};
    info.cbSize = sizeof (info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"open";
    info.lpFile = setup.getFullPathName().toWideCharPointer();
    info.lpParameters = parameters.toWideCharPointer();
    info.nShow = SW_SHOWNORMAL;
    AllowSetForegroundWindow (ASFW_ANY);   // so the question of Windows comes to the front
    const bool started = ShellExecuteExW (&info) && info.hProcess != nullptr;
    if (com)
        CoUninitialize();

    DWORD exitCode = 1;
    bool permitted = false, finished = false;
    while (started && ! stopped() && ! finished)
    {
        permitted = permitted || WaitForSingleObject (allowed, 0) == WAIT_OBJECT_0;
        if (permitted && standalone)
            break;
        finished = WaitForSingleObject (info.hProcess, 100) == WAIT_OBJECT_0;
    }
    permitted = permitted || WaitForSingleObject (allowed, 0) == WAIT_OBJECT_0;
    if (finished)
        GetExitCodeProcess (info.hProcess, &exitCode);
    if (info.hProcess != nullptr)
        CloseHandle (info.hProcess);
    CloseHandle (allowed);

    if (stopped())
        return;
    if (! started)
        return fail ("The installer could not be started.");
    if (! permitted)
        return setState (State::available);   // the user said no to Windows: nothing happened

    if (standalone && ! finished)
    {
        // the setup waits for this process; closing saves the sound
        juce::MessageManager::callAsync ([] { if (auto& quit = StandaloneHooks::controller().close) quit(); });
        return;
    }
    if (exitCode != 0)
        return fail ("The installer stopped before it was done.");
    setState (State::installed);
   #else
    fail ("Updates are installed by hand on this system.");
   #endif
}
