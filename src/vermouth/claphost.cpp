#include "claphost.h"
#include <algorithm>
#include <cmath>
#include <type_traits>
#include <future>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {
constexpr UINT callbackMessage = WM_APP + 1;
constexpr UINT restartMessage = WM_APP + 2;
void CLAP_ABI logMessage(const clap_host_t*, clap_log_severity, const char* message) {
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}
const clap_host_log_t logger{logMessage};
}

bool ClapHost::Open(const std::filesystem::path& path, const std::string& id, unsigned sampleRate) {
    std::promise<bool> ready;
    auto result = ready.get_future();
    controlThread = std::thread([this, path, id, sampleRate, signal = std::move(ready)]() mutable {
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        controlId = GetCurrentThreadId();
        bool opened = false;
        try { opened = Initialize(path, id, sampleRate); } catch (...) {}
        signal.set_value(opened);
        while (opened && GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (!message.hwnd && message.message == callbackMessage) {
                plugin->on_main_thread(plugin);
            } else if (!message.hwnd && message.message == restartMessage) {
                std::lock_guard<std::mutex> lock(processing);
                Stop();
                active = CheckPorts() && plugin->activate(plugin, rate, 1, capacity);
                failed = !active;
            } else {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        Stop();
        if (plugin) plugin->destroy(plugin);
        if (entry) entry->deinit();
        if (module) FreeLibrary(module);
    });
    const bool opened = result.get();
    if (!opened) controlThread.join();
    return opened;
}

bool ClapHost::Initialize(const std::filesystem::path& path, const std::string& id, unsigned sampleRate) {
    rate = sampleRate;
    host = {CLAP_VERSION, this, "Vermouth CLAP", "Vermouth", "", "1.0",
        [](const clap_host_t*, const char* key) -> const void* {
            return std::strcmp(key, CLAP_EXT_LOG) == 0 ? &logger : nullptr;
        },
        [](const clap_host_t* h) { PostThreadMessageW(static_cast<ClapHost*>(h->host_data)->controlId, restartMessage, 0, 0); },
        [](const clap_host_t*) {}, // Pull host processes every requested frame, including after sleep.
        [](const clap_host_t* h) { PostThreadMessageW(static_cast<ClapHost*>(h->host_data)->controlId, callbackMessage, 0, 0); }};
    module = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) return false;
    auto candidate = reinterpret_cast<const clap_plugin_entry_t*>(GetProcAddress(module, "clap_entry"));
    if (!candidate || !clap_version_is_compatible(candidate->clap_version) ||
        !candidate->init(path.u8string().c_str())) return false;
    entry = candidate;
    auto factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    if (!factory) return false;
    const auto count = factory->get_plugin_count(factory);
    if (id.empty() && count != 1) return false;
    for (uint32_t i = 0; i < count; ++i) {
        auto desc = factory->get_plugin_descriptor(factory, i);
        if (!desc || !clap_version_is_compatible(desc->clap_version) || (!id.empty() && id != desc->id)) continue;
        plugin = factory->create_plugin(factory, &host, desc->id);
        break;
    }
    if (!plugin || !plugin->init(plugin) || !CheckPorts()) return false;
    active = plugin->activate(plugin, rate, 1, capacity);
    return active;
}

bool ClapHost::CheckPorts() {
    auto ports = static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS));
    auto notes = static_cast<const clap_plugin_note_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_NOTE_PORTS));
    clap_audio_port_info_t output{};
    clap_note_port_info_t input{};
    if (!ports || ports->count(plugin, true) || ports->count(plugin, false) != 1 ||
        !ports->get(plugin, 0, false, &output) || output.channel_count < 1 || output.channel_count > 2 ||
        !notes || !notes->get(plugin, 0, true, &input) || !(input.supported_dialects & CLAP_NOTE_DIALECT_MIDI)) return false;
    channels = output.channel_count;
    return true;
}

void ClapHost::Stop() {
    if (started) plugin->stop_processing(plugin);
    started = false;
    if (active) plugin->deactivate(plugin);
    active = false;
}
ClapHost::~ClapHost() {
    if (controlThread.joinable()) {
        PostThreadMessageW(controlId, WM_QUIT, 0, 0);
        controlThread.join();
    }
}
void ClapHost::Short(uint32_t packed) {
    Event event;
    event.midi.header = {sizeof(event.midi), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0};
    for (unsigned i = 0; i < 3; ++i) event.midi.data[i] = static_cast<uint8_t>(packed >> (8*i));
    events.push_back(std::move(event));
}
void ClapHost::Long(const uint8_t* bytes, uint32_t size) {
    Event event;
    event.bytes.assign(bytes, bytes + size);
    event.sysex.header = {sizeof(event.sysex), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI_SYSEX, 0};
    event.sysex.size = size;
    event.sysex.buffer = event.bytes.data();
    events.push_back(std::move(event));
}

template<class Sample> void ClapHost::Render(Sample* output, unsigned frames) {
    std::lock_guard<std::mutex> lock(processing);
    clap_input_events_t input{this,
        [](const clap_input_events_t* in) { return static_cast<uint32_t>(static_cast<ClapHost*>(in->ctx)->events.size()); },
        [](const clap_input_events_t* in, uint32_t i) -> const clap_event_header_t* {
            const auto& list = static_cast<ClapHost*>(in->ctx)->events;
            if (i >= list.size()) return nullptr;
            return list[i].bytes.empty() ? &list[i].midi.header : &list[i].sysex.header;
        }};
    clap_output_events_t outgoing{nullptr, [](const clap_output_events_t*, const clap_event_header_t*) { return false; }};
    while (frames) {
        if (!failed && !started) started = plugin->start_processing(plugin);
        if (failed || !started) {
            std::fill_n(output, size_t(frames)*2, Sample{});
            throw std::runtime_error("CLAP processing unavailable");
        }
        float* planar[] = {audio[0].data(), audio[1].data()};
        clap_audio_buffer_t buffer{};
        buffer.data32 = planar;
        buffer.channel_count = channels;
        clap_process_t block{};
        block.frames_count = std::min(capacity, frames);
        block.steady_time = position;
        block.in_events = &input;
        block.out_events = &outgoing;
        block.audio_outputs = &buffer;
        block.audio_outputs_count = 1;
        const auto status = plugin->process(plugin, &block);
        events.clear();
        if (status == CLAP_PROCESS_ERROR) {
            std::fill_n(output, size_t(frames)*2, Sample{});
            failed = true;
            throw std::runtime_error("CLAP process failed");
        }
        for (unsigned i = 0; i < block.frames_count; ++i) {
            for (unsigned ch = 0; ch < 2; ++ch) {
                unsigned src = std::min(ch, channels - 1);
                auto value = planar[src][(buffer.constant_mask & (1ull << src)) ? 0 : i];
                if constexpr (std::is_same_v<Sample, float>) {
                    *output++ = std::isfinite(value) ? value : 0.0f;
                } else {
                    double scaled = std::isfinite(value) ? std::round(double(value)*32767.0) : 0;
                    *output++ = static_cast<Sample>(std::clamp(scaled, double(std::numeric_limits<Sample>::min()),
                                                                double(std::numeric_limits<Sample>::max())));
                }
            }
        }
        position += block.frames_count;
        frames -= block.frames_count;
    }
}
template void ClapHost::Render(float*, unsigned);
template void ClapHost::Render(int16_t*, unsigned);
template void ClapHost::Render(int32_t*, unsigned);


