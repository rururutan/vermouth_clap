#include <windows.h>
#include <filesystem>
#include <cstdio>
#include <string>
#include <cstdint>
#include <vector>
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#expr); return 1; } } while (false)
int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 3);
    namespace fs = std::filesystem;
    auto dir = fs::absolute(L"test-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directory(dir);
    auto dll = dir / L"vermouth.dll";
    auto ini = dir / L"vermouth.ini";
    fs::copy_file(argv[1], dll);
    fs::copy_file(argv[2], dir / L"test.clap");
    HMODULE module = LoadLibraryW(dll.c_str());
    CHECK(module);
#define IMPORT(name, type) auto name = reinterpret_cast<type>(GetProcAddress(module,"vermouth_" #name)); CHECK(name)
    IMPORT(Open, int(WINAPI*)(unsigned));
    IMPORT(Close, int(WINAPI*)());
    IMPORT(Write, int(WINAPI*)(uint8_t));
    IMPORT(ShortMsg, int(WINAPI*)(uint32_t));
    IMPORT(LongMsg, int(WINAPI*)(const uint8_t*,uint32_t));
    IMPORT(Get16, int(WINAPI*)(int16_t*,uint32_t));
    IMPORT(GetFloat, int(WINAPI*)(float*,uint32_t));
    IMPORT(Get32, int(WINAPI*)(int32_t*,uint32_t));
    IMPORT(SetParent, HWND(WINAPI*)(HWND));
    CHECK(Close() == -1 && Open(44100) == -1);
    CHECK(WritePrivateProfileStringW(L"CLAP",L"Module",L"test.clap",ini.c_str()));
    CHECK(WritePrivateProfileStringW(L"CLAP",L"PluginId",L"unknown",ini.c_str()));
    CHECK(Open(44100) == -1);
    CHECK(WritePrivateProfileStringW(L"CLAP",L"PluginId",L"test.vermouth",ini.c_str()));
    for (unsigned rate : {44100,48000}) {
        CHECK(Open(rate) == 0 && Open(rate) == -1);
        int32_t pair[2]{1,1};
        CHECK(Get32(pair,1) == 0 && pair[0] == 0 && pair[1] == 0);
        CHECK(ShortMsg(0x403c90) == 0 && Get32(nullptr,0) == 0);
        std::vector<int32_t> wide(4098);
        CHECK(Get32(wide.data(),2049) == 0);
        for (size_t i=0;i<wide.size();i+=2) CHECK(wide[i]==16384 && wide[i+1]==-16384);
        CHECK(Write(0xc0)==0 && Write(1)==0 && Write(0xf8)==0 && Write(32)==0);
        int16_t pair16[2]{};
        CHECK(Get16(pair16,1)==0 && pair16[0]==8192 && pair16[1]==-8192);
        uint8_t sysex[]{0xf0,0x7d,16,0xf7};
        CHECK(LongMsg(sysex,4)==0);
        sysex[2]=0;
        CHECK(Get32(pair,1)==0 && pair[0]==4096);
        for (auto byte : sysex) CHECK(Write(byte)==0);
        CHECK(Get32(pair,1)==0 && pair[0]==0);
        CHECK(ShortMsg(0x7f3c90)==0 && GetFloat(nullptr,0)==0 && GetFloat(nullptr,1)==-1);
        std::vector<float> samples(2050);
        CHECK(GetFloat(samples.data(),1025)==0);
        for (size_t i=0;i<samples.size();i+=2) CHECK(samples[i]==1.234567f && samples[i+1]==-1.234567f);
        CHECK(Close()==0 && GetFloat(nullptr,0)==-1);
    }
    FreeLibrary(module);
    fs::remove_all(dir);
}

