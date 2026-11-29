#include "SingleInstance.h"
#include <juce_events/juce_events.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <unistd.h>

namespace vm
{
juce::String SingleInstance::socketPath (bool legacy)
{
    const char* dir = std::getenv ("XDG_RUNTIME_DIR");
    return juce::String (dir != nullptr ? dir : "/tmp") + (legacy ? "/virtual-mixer-" : "/vmix-") + juce::String ((int) getuid()) + ".sock";
}

static bool makeAddress (sockaddr_un& addr, bool legacy = false)
{
    const auto path = SingleInstance::socketPath (legacy);
    std::memset (&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if ((size_t) path.getNumBytesAsUTF8() >= sizeof addr.sun_path) return false;
    std::strcpy (addr.sun_path, path.toRawUTF8());
    return true;
}

SingleInstance::SingleInstance() : juce::Thread ("SingleInstance") {}

SingleInstance::~SingleInstance()
{
    stopThread (2000);
    if (fd >= 0)
    {
        ::close (fd);
        ::unlink (socketPath().toRawUTF8());
    }
}

bool SingleInstance::isRunning (bool legacy)
{
    sockaddr_un addr;
    if (! makeAddress (addr, legacy)) return false;
    const int s = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return false;
    const bool ok = ::connect (s, (sockaddr*) &addr, sizeof addr) == 0; // an empty message is ignored
    ::close (s);
    return ok;
}

bool SingleInstance::sendToRunning (const juce::String& message, bool legacy)
{
    sockaddr_un addr;
    if (! makeAddress (addr, legacy)) return false;
    const int s = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return false;
    const bool ok = ::connect (s, (sockaddr*) &addr, sizeof addr) == 0;
    if (ok)
    {
        const auto data = message + "\n";
        [[maybe_unused]] auto n = ::write (s, data.toRawUTF8(), data.getNumBytesAsUTF8());
    }
    ::close (s);
    return ok;
}

bool SingleInstance::listen (std::function<void (const juce::String&)> handler)
{
    onMessage = std::move (handler);
    sockaddr_un addr;
    if (! makeAddress (addr)) return false;
    ::unlink (addr.sun_path); // stale socket from a crashed run (nobody answered sendToRunning)
    fd = ::socket (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    if (::bind (fd, (sockaddr*) &addr, sizeof addr) != 0 || ::listen (fd, 4) != 0)
    {
        ::close (fd);
        fd = -1;
        return false;
    }
    startThread (juce::Thread::Priority::low);
    return true;
}

void SingleInstance::run()
{
    while (! threadShouldExit())
    {
        pollfd p { fd, POLLIN, 0 };
        if (::poll (&p, 1, 250) <= 0) continue;
        const int c = ::accept4 (fd, nullptr, nullptr, SOCK_CLOEXEC);
        if (c < 0) continue;
        char buf[1024];
        juce::String msg;
        pollfd pc { c, POLLIN, 0 };
        while (::poll (&pc, 1, 500) > 0)
        {
            const auto n = ::read (c, buf, sizeof buf);
            if (n <= 0) break;
            msg += juce::String::fromUTF8 (buf, (int) n);
            if (msg.containsChar ('\n')) break;
        }
        ::close (c);
        auto handler = onMessage;
        juce::MessageManager::callAsync ([handler, msg] { if (handler) handler (msg.trim()); });
    }
}
}
