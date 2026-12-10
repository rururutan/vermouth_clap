#include "compiler.h"
#include "dllmain.h"
#include "claphost.h"
#include <memory>
#include <mutex>
#include <string>
#include <vector>

HWND hWndMain = nullptr;
HINSTANCE hInst = nullptr;
static std::unique_ptr<ClapHost> instrument;
static std::mutex s_mutex;
static std::vector<UINT8> midi_buff;
static UINT8 midi_status = 0;
static unsigned midi_length = 0;
static bool midi_exclusive = false;
static bool midi_overflow = false;

static void ResetMidi()
{
    midi_buff.clear();
    midi_status = 0;
    midi_length = 0;
    midi_exclusive = midi_overflow = false;
}

static std::wstring ReadSetting(const std::filesystem::path& ini, const wchar_t* key)
{
    wchar_t value[32768];
    const auto count = GetPrivateProfileStringW(L"CLAP", key, L"", value, _countof(value), ini.c_str());
    if (count >= _countof(value) - 1) throw std::length_error("INI setting too long");
    return value;
}
DLLAPI int WINAPI vermouth_Open(UINT sample_rate)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (instrument || sample_rate == 0) return -1;
    try
    {
        wchar_t module[32768], expanded[32768];
        const auto count = GetModuleFileNameW(hInst, module, _countof(module));
        if (!count || count >= _countof(module)) return -1;
        std::filesystem::path ini(module);
        ini.replace_extension(L".ini");
        const auto setting = ReadSetting(ini, L"Module");
        if (setting.empty()) return -1;
        const auto length = ExpandEnvironmentStringsW(setting.c_str(), expanded, _countof(expanded));
        if (!length || length > _countof(expanded)) return -1;
        auto host = std::make_unique<ClapHost>();
        auto id = std::filesystem::path(ReadSetting(ini, L"PluginId")).u8string();
        if (!host->Open(ini.parent_path() / expanded, id, sample_rate)) return -1;
        instrument = std::move(host);
        ResetMidi();
        return 0;
    }
    catch (...) { return -1; }
}
DLLAPI int WINAPI vermouth_Close(void)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument) return -1;
    instrument.reset();
    ResetMidi();
    return 0;
}
DLLAPI int WINAPI vermouth_Write(UINT8 data)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument) return -1;
    // Realtime messages must not interrupt running status or SysEx.
    
    try
    {
        if (data >= 0xf8) { instrument->Short(data); return 0; }
        if (midi_exclusive && data == 0xf7)
        {
            if (!midi_overflow)
            {
                midi_buff.push_back(data);
                instrument->Long(midi_buff.data(), static_cast<UINT>(midi_buff.size()));
            }
            ResetMidi();
            return 0;
        }
        if (data & 0x80)
        {
            ResetMidi();
            if (data == 0xf0)
            {
                midi_exclusive = true;
                midi_buff.push_back(data);
                return 0;
            }
            midi_status = data;
            if (data < 0xf0) midi_length = (data & 0xe0) == 0xc0 ? 2 : 3;
            else if (data == 0xf1 || data == 0xf3) midi_length = 2;
            else if (data == 0xf2) midi_length = 3;
            else { ResetMidi(); if (data != 0xf6) return -1; instrument->Short(data); return 0; }
            midi_buff.push_back(data);
            return 0;
        }
        if (midi_exclusive)
        {
            if (midi_buff.size() >= UINT32_MAX - 1) midi_overflow = true;
            if (!midi_overflow) midi_buff.push_back(data);
            return midi_overflow ? -1 : 0;
        }
        if (!midi_status) return -1;
        if (midi_buff.empty()) midi_buff.push_back(midi_status);
        midi_buff.push_back(data);
        if (midi_buff.size() == midi_length)
        {
            UINT32 message = midi_buff[0] | (UINT32(midi_buff[1]) << 8);
            if (midi_length == 3) message |= UINT32(midi_buff[2]) << 16;
            instrument->Short(message);
            midi_buff.clear();
            if (midi_status >= 0xf0) ResetMidi();
        }
        return 0;
    }
    catch (...) { ResetMidi(); return -1; }
}
DLLAPI int WINAPI vermouth_ShortMsg(UINT32 data)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument) return -1;
    try { instrument->Short(data); return 0; } catch (...) { return -1; }
}
DLLAPI int WINAPI vermouth_LongMsg(const UINT8* sysex, UINT32 len)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument || !sysex || len < 2 || sysex[0] != 0xf0 || sysex[len - 1] != 0xf7) return -1;
    try { instrument->Long(sysex, len); return 0; } catch (...) { return -1; }
}
DLLAPI int WINAPI vermouth_Get16(SINT16* pcm, UINT32 size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument || (!pcm && size)) return -1;
    try { instrument->Render(pcm, size); return 0; } catch (...) { return -1; }
}
DLLAPI int WINAPI vermouth_Get32(SINT32* pcm, UINT32 size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument || (!pcm && size)) return -1;
    try { instrument->Render(pcm, size); return 0; } catch (...) { return -1; }
}
DLLAPI int WINAPI vermouth_GetFloat(float* pcm, UINT32 size)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (!instrument || (!pcm && size)) return -1;
    try { instrument->Render(pcm, size); return 0; } catch (...) { return -1; }
}
DLLAPI HWND WINAPI vermouth_SetParent(HWND hWnd)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    const HWND previous = hWndMain;
    hWndMain = hWnd;
    return previous;
}
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) hInst = instance;
    return TRUE;
}




