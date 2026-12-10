#pragma once
#include <windows.h>
#include <clap/clap.h>
#include <filesystem>
#include <vector>
#include <array>
#include <mutex>
#include <thread>

class ClapHost {
public:
    bool Open(const std::filesystem::path&, const std::string& id, unsigned rate);
    ~ClapHost();
    void Short(uint32_t packed);
    void Long(const uint8_t* bytes, uint32_t length);
    template<class Sample> void Render(Sample* output, unsigned frames);

private:
    struct Event {
        clap_event_midi_t midi{};
        clap_event_midi_sysex_t sysex{};
        std::vector<uint8_t> bytes;
    };
    static constexpr unsigned capacity = 1024;
    bool Initialize(const std::filesystem::path&, const std::string&, unsigned);
    bool CheckPorts();
    void Stop();
    std::thread controlThread;
    DWORD controlId{};
    HMODULE module{};
    const clap_plugin_entry_t* entry{};
    const clap_plugin_t* plugin{};
    clap_host_t host{};
    std::mutex processing;
    bool active{}, started{}, failed{};
    unsigned rate{}, channels{};
    int64_t position{};
    std::array<std::array<float, capacity>, 2> audio{};
    std::vector<Event> events;
};

