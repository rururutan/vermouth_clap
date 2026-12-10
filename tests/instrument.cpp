#include <clap/clap.h>
#include <cstring>
#include <algorithm>

namespace {
const clap_plugin_descriptor_t desc{CLAP_VERSION, "test.vermouth", "Vermouth test"};
float level;
bool running;
const clap_plugin_audio_ports_t audioPorts{
    [](const clap_plugin_t*, bool in) -> uint32_t { return in ? 0 : 1; },
    [](const clap_plugin_t*, uint32_t index, bool in, clap_audio_port_info_t* port) {
        port->channel_count = 2;
        return !in && index == 0;
    }};
const clap_plugin_note_ports_t notePorts{
    [](const clap_plugin_t*, bool in) -> uint32_t { return in ? 1 : 0; },
    [](const clap_plugin_t*, uint32_t index, bool in, clap_note_port_info_t* port) {
        port->supported_dialects = CLAP_NOTE_DIALECT_MIDI;
        return in && index == 0;
    }};
clap_process_status CLAP_ABI process(const clap_plugin_t*, const clap_process_t* p) {
    if (!running || !p->frames_count || p->frames_count > 1024) return CLAP_PROCESS_ERROR;
    for (uint32_t i = 0; i < p->in_events->size(p->in_events); ++i) {
        auto event = p->in_events->get(p->in_events, i);
        if (event->time) return CLAP_PROCESS_ERROR;
        if (event->type == CLAP_EVENT_MIDI) {
            auto data = reinterpret_cast<const clap_event_midi_t*>(event)->data;
            if (data[0] == 0x90) level = data[2] == 127 ? 1.234567f : data[2] / 128.f;
            if (data[0] == 0xc0) level = data[1] / 128.f;
        } else if (event->type == CLAP_EVENT_MIDI_SYSEX) {
            auto msg = reinterpret_cast<const clap_event_midi_sysex_t*>(event);
            if (msg->size == 4 && msg->buffer[1] == 0x7d && msg->buffer[3] == 0xf7)
                level = msg->buffer[2] / 128.f;
        }
    }
    for (unsigned ch = 0; ch < 2; ++ch)
        std::fill_n(p->audio_outputs[0].data32[ch], p->frames_count, ch ? -level : level);
    return CLAP_PROCESS_CONTINUE;
}
const clap_plugin_t plugin{&desc, nullptr,
    [](const clap_plugin_t*) { return true; }, [](const clap_plugin_t*) {},
    [](const clap_plugin_t*, double, uint32_t min, uint32_t) { level = 0; return min == 1; },
    [](const clap_plugin_t*) {}, [](const clap_plugin_t*) { return running = true; },
    [](const clap_plugin_t*) { running = false; }, [](const clap_plugin_t*) {}, process,
    [](const clap_plugin_t*, const char* id) -> const void* {
        if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &audioPorts;
        if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS)) return &notePorts;
        return nullptr;
    }, [](const clap_plugin_t*) {}};
const clap_plugin_factory_t factory{
    [](const clap_plugin_factory_t*) -> uint32_t { return 1; },
    [](const clap_plugin_factory_t*, uint32_t) { return &desc; },
    [](const clap_plugin_factory_t*, const clap_host_t*, const char*) { return &plugin; }};
}
extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry{CLAP_VERSION,
    [](const char*) { return true; }, []() {},
    [](const char* id) -> const void* { return !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &factory : nullptr; }};
