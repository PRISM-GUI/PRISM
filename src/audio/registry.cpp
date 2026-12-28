#include <prism/audio/backend.hpp>

#if defined(PRISM_SDL_BACKENDS)
#include "../backends/sdl_registered.hpp"
#endif

#include <algorithm>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace prism::audio {
namespace {

// The live backends, in registration order. A function-local static so that a backend registering
// from another static's constructor cannot run before it.
std::mutex& registry_mutex()
{
    static std::mutex mutex;
    return mutex;
}

// SDL's devices are there from the start when the software backend is built: named here, not
// registered from a static object, which a static link would drop (backends/sdl_registered.hpp).
std::vector<DeviceBackend*> initial_backends()
{
#if defined(PRISM_SDL_BACKENDS)
    return {&sdl_audio_backend()};
#else
    return {};
#endif
}

std::vector<DeviceBackend*>& registry()
{
    static std::vector<DeviceBackend*> backends = initial_backends();
    return backends;
}

// The capture side's registry, kept apart from the playback one: a port registers its microphone
// family here, and the two lists never mix their ids.
std::vector<CaptureBackend*> initial_capture_backends()
{
#if defined(PRISM_SDL_BACKENDS)
    return {&sdl_capture_backend()};
#else
    return {};
#endif
}

std::vector<CaptureBackend*>& capture_registry()
{
    static std::vector<CaptureBackend*> backends = initial_capture_backends();
    return backends;
}

bool lists(const std::vector<DeviceInfo>& devices, std::string_view id)
{
    return std::ranges::any_of(devices, [id](const DeviceInfo& device) { return device.id == id; });
}

// The default device first: that is the one a bare Output plays on, and a bare Input records from.
// Two passes rather than stable_sort, whose temporary buffer libstdc++ 14 frees with the wrong call
// (ASan's alloc-dealloc-mismatch; fixed in GCC 15 by the PR #105258 rework).
std::vector<DeviceInfo> defaults_first(std::vector<DeviceInfo> all)
{
    std::vector<DeviceInfo> ordered;
    ordered.reserve(all.size());
    for (const bool is_default : {true, false})
        for (auto& device : all)
            if (device.is_default == is_default) ordered.push_back(std::move(device));
    return ordered;
}

// What a registry does, written once for the playback backends and the capture ones.
template <typename Backend>
void add_to(std::vector<Backend*>& list, Backend& backend)
{
    const std::lock_guard lock{registry_mutex()};
    if (std::ranges::find(list, &backend) == list.end()) list.push_back(&backend);
}

template <typename Backend>
void remove_from(std::vector<Backend*>& list, Backend& backend)
{
    const std::lock_guard lock{registry_mutex()};
    std::erase(list, &backend);
}

template <typename Backend>
std::vector<DeviceInfo> listed(std::vector<Backend*>& list)
{
    // The lock is held while a backend answers: it keeps an unregistered backend from being asked.
    const std::lock_guard lock{registry_mutex()};
    std::vector<DeviceInfo> all;
    for (auto* backend : list) {
        auto devices = backend->devices();
        std::ranges::move(devices, std::back_inserter(all));
    }
    return defaults_first(std::move(all));
}

// Under the caller's lock: the one backend that lists `id`.
template <typename Backend>
Backend* backend_of(std::vector<Backend*>& list, std::string_view id)
{
    for (auto* backend : list)
        if (lists(backend->devices(), id)) return backend;
    return nullptr;
}

} // namespace

bool DeviceInfo::accepts(const Format& format) const
{
    if (format.channels <= 0 || format.channels > max_channels) return false;
    return rates.empty() || std::ranges::find(rates, format.sample_rate) != rates.end();
}

void register_backend(DeviceBackend& backend) { add_to(registry(), backend); }
void unregister_backend(DeviceBackend& backend) { remove_from(registry(), backend); }
std::vector<DeviceInfo> devices() { return listed(registry()); }

std::unique_ptr<DeviceStream> open_device(std::string_view id, const Format& format, PullFn pull,
                                          std::string& error)
{
    const std::lock_guard lock{registry_mutex()};
    if (auto* backend = backend_of(registry(), id)) return backend->open(id, format, std::move(pull), error);
    error = "no such device";
    return nullptr;
}

void register_capture_backend(CaptureBackend& backend) { add_to(capture_registry(), backend); }
void unregister_capture_backend(CaptureBackend& backend) { remove_from(capture_registry(), backend); }
std::vector<DeviceInfo> capture_devices() { return listed(capture_registry()); }

std::unique_ptr<DeviceStream> open_capture_device(std::string_view id, const Format& format, PushFn push,
                                                  std::string& error)
{
    const std::lock_guard lock{registry_mutex()};
    if (auto* backend = backend_of(capture_registry(), id)) return backend->open(id, format, std::move(push));
    error = "no such device";
    return nullptr;
}

} // namespace prism::audio
