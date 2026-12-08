// VegaDdjUsbProbe - talks to the Pioneer DDJ-1000's sound card directly over USB (WinUSB, no Pioneer driver).
// Step 1 of "DDJ-1000 (direct USB)" for computers without a Pioneer driver (Windows on ARM / Snapdragon).
//
// Prerequisite: WinUSB installed on the DDJ-1000's audio interface with Zadig (https://zadig.akeo.ie).
// What it does:
//   1. finds the DDJ-1000 (USB 2B73:0020) bound to WinUSB and prints its USB descriptors
//   2. sends the wake-up message documented by the Linux driver patch (clears "NO AUDIO DRIVER")
//   3. selects the streaming setting and plays a quiet 440 Hz test tone on MASTER and HEADPHONES,
//      paced by the DDJ's own input stream (implicit feedback), and counts what happened
// Everything is printed and written to "ddj-usb-probe-log.txt" next to the program.
//
// Usage: VegaDdjUsbProbe.exe [seconds]        (default 6 s of test tone, 0 = descriptors + wake-up only)

#ifndef _WIN32
#include <cstdio>
int main() { std::puts ("VegaDdjUsbProbe runs on Windows only."); return 1; }
#else

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <initguid.h>
#include <winusb.h>
#include <usb.h>
#include <cstdio>
#include <cstdarg>
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>

#pragma comment (lib, "setupapi.lib")
#pragma comment (lib, "winusb.lib")
#pragma comment (lib, "ole32.lib")

static FILE* logFile = nullptr;
static void say (const char* fmt, ...)
{
    char buf[2048];
    va_list a; va_start (a, fmt); vsnprintf (buf, sizeof (buf), fmt, a); va_end (a);
    std::fputs (buf, stdout); std::fflush (stdout);
    if (logFile) { std::fputs (buf, logFile); std::fflush (logFile); }
}
static std::string lastError()
{
    const DWORD e = GetLastError();
    char* msg = nullptr;
    FormatMessageA (FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPSTR) &msg, 0, nullptr);
    std::string s = "error " + std::to_string (e) + (msg ? std::string (" - ") + msg : std::string());
    if (msg) LocalFree (msg);
    while (! s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

// ---------------------------------------------------------------- finding the DDJ on WinUSB
struct Found { std::wstring path, hwid, service; };

static std::wstring regString (HDEVINFO set, SP_DEVINFO_DATA& d, DWORD prop)
{
    wchar_t buf[2048] = {};
    DWORD type = 0;
    if (! SetupDiGetDeviceRegistryPropertyW (set, &d, prop, &type, (PBYTE) buf, sizeof (buf) - 4, nullptr)) return {};
    std::wstring s;
    for (const wchar_t* p = buf; *p; p += wcslen (p) + 1) { if (! s.empty()) s += L" | "; s += p; if (type != REG_MULTI_SZ) break; }
    return s;
}

static std::vector<Found> findDdj()
{
    std::vector<Found> out;
    HDEVINFO set = SetupDiGetClassDevsW (nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA d { sizeof (d) };
    for (DWORD i = 0; SetupDiEnumDeviceInfo (set, i, &d); ++i)
    {
        const auto hw = regString (set, d, SPDRP_HARDWAREID);
        std::wstring up = hw; for (auto& c : up) c = (wchar_t) towupper (c);
        if (up.find (L"VID_2B73&PID_0020") == std::wstring::npos) continue;
        Found f; f.hwid = hw; f.service = regString (set, d, SPDRP_SERVICE);
        // the interface GUID Zadig (or any WinUSB INF) registered for this device
        HKEY k = SetupDiOpenDevRegKey (set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (k != INVALID_HANDLE_VALUE)
        {
            wchar_t g[512] = {}; DWORD sz = sizeof (g) - 4, type = 0;
            if (RegQueryValueExW (k, L"DeviceInterfaceGUIDs", nullptr, &type, (LPBYTE) g, &sz) != ERROR_SUCCESS)
            { sz = sizeof (g) - 4; RegQueryValueExW (k, L"DeviceInterfaceGUID", nullptr, &type, (LPBYTE) g, &sz); }
            RegCloseKey (k);
            GUID guid {};
            if (g[0] && SUCCEEDED (CLSIDFromString (g, &guid)))
            {
                HDEVINFO is = SetupDiGetClassDevsW (&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
                SP_DEVICE_INTERFACE_DATA idata { sizeof (idata) };
                if (is != INVALID_HANDLE_VALUE && SetupDiEnumDeviceInterfaces (is, nullptr, &guid, 0, &idata))
                {
                    DWORD need = 0;
                    SetupDiGetDeviceInterfaceDetailW (is, &idata, nullptr, 0, &need, nullptr);
                    std::vector<BYTE> mem (need + 8);
                    auto* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*) mem.data();
                    det->cbSize = sizeof (SP_DEVICE_INTERFACE_DETAIL_DATA_W);
                    if (SetupDiGetDeviceInterfaceDetailW (is, &idata, det, need, nullptr, nullptr)) f.path = det->DevicePath;
                }
                if (is != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList (is);
            }
        }
        out.push_back (f);
    }
    SetupDiDestroyDeviceInfoList (set);
    return out;
}

// ---------------------------------------------------------------- descriptors
struct Ep { int iface = -1, alt = -1; UCHAR addr = 0, attr = 0, interval = 0; USHORT maxPacket = 0; };

static std::vector<Ep> dumpConfig (WINUSB_INTERFACE_HANDLE h)
{
    std::vector<Ep> eps;
    UCHAR buf[4096]; ULONG len = 0;
    if (! WinUsb_GetDescriptor (h, USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0, buf, sizeof (buf), &len)) { say ("  config descriptor: %s\n", lastError().c_str()); return eps; }
    say ("  configuration descriptor: %lu bytes\n", len);
    int iface = -1, alt = -1;
    for (ULONG p = 0; p + 2 <= len && buf[p] >= 2; p += buf[p])
    {
        const UCHAR l = buf[p], t = buf[p + 1];
        if (t == USB_INTERFACE_DESCRIPTOR_TYPE && l >= 9)
        {
            iface = buf[p + 2]; alt = buf[p + 3];
            say ("  interface %d alt %d: %d endpoints, class %02X/%02X/%02X\n", iface, alt, buf[p + 4], buf[p + 5], buf[p + 6], buf[p + 7]);
        }
        else if (t == USB_ENDPOINT_DESCRIPTOR_TYPE && l >= 7)
        {
            Ep e; e.iface = iface; e.alt = alt; e.addr = buf[p + 2]; e.attr = buf[p + 3];
            e.maxPacket = (USHORT) (buf[p + 4] | (buf[p + 5] << 8)); e.interval = buf[p + 6];
            static const char* types[] { "control", "isochronous", "bulk", "interrupt" };
            static const char* syncs[] { "none", "async", "adaptive", "sync" };
            static const char* usages[] { "data", "feedback", "implicit-feedback data", "?" };
            say ("    endpoint 0x%02X %s %s sync=%s usage=%s maxPacket=%u (+%u per microframe) bInterval=%u\n", e.addr, (e.addr & 0x80) ? "IN " : "OUT",
                 types[e.attr & 3], syncs[(e.attr >> 2) & 3], usages[(e.attr >> 4) & 3], e.maxPacket & 0x7FF, (e.maxPacket >> 11) & 3, e.interval);
            eps.push_back (e);
        }
        else say ("    descriptor type 0x%02X, %u bytes\n", t, l);
    }
    return eps;
}

// ---------------------------------------------------------------- streaming test
static int streamTest (WINUSB_INTERFACE_HANDLE h, double seconds)
{
    if (! WinUsb_SetCurrentAlternateSetting (h, 1)) { say ("  select streaming setting (alt 1): FAILED %s\n", lastError().c_str()); return 3; }
    say ("  alt setting 1 selected\n");

    UCHAR inPipe = 0, outPipe = 0;
    WINUSB_PIPE_INFORMATION_EX inInfo {}, outInfo {};
    USB_INTERFACE_DESCRIPTOR idesc {};
    WinUsb_QueryInterfaceSettings (h, 1, &idesc);
    for (UCHAR i = 0; i < idesc.bNumEndpoints; ++i)
    {
        WINUSB_PIPE_INFORMATION_EX pi {};
        if (! WinUsb_QueryPipeEx (h, 1, i, &pi)) continue;
        say ("  pipe 0x%02X type %d maxPacket %u interval %u maxBytesPerInterval %lu\n", pi.PipeId, (int) pi.PipeType, pi.MaximumPacketSize, pi.Interval, pi.MaximumBytesPerInterval);
        if (pi.PipeType != UsbdPipeTypeIsochronous) continue;
        if (pi.PipeId == 0x82 || ((pi.PipeId & 0x80) && ! inPipe)) { inPipe = pi.PipeId; inInfo = pi; }
        if (pi.PipeId == 0x01 || (! (pi.PipeId & 0x80) && ! outPipe)) { outPipe = pi.PipeId; outInfo = pi; }
    }
    if (! inPipe || ! outPipe) { say ("  isochronous IN / OUT pipes not found on alt 1\n"); return 4; }

    USHORT speed = 0; ULONG sl = 1; UCHAR sp = 0;
    WinUsb_QueryDeviceInformation (h, DEVICE_SPEED, &sl, &sp); speed = sp;
    const bool hs = speed >= 3;   // HighSpeed = 3
    say ("  device speed: %s\n", hs ? "high speed (USB 2.0)" : "full/low speed");

    // packets per millisecond for each pipe
    auto perMs = [&] (const WINUSB_PIPE_INFORMATION_EX& p)
    {
        if (! hs) return 1;
        // WinUSB reports Interval for high speed in microframes on some versions, as the exponent on others: accept both
        int uf = p.Interval;
        if (uf != 1 && uf != 2 && uf != 4 && uf != 8) uf = 1 << (std::max (1, (int) p.Interval) - 1);
        return std::max (1, 8 / uf);
    };
    const int inPk = perMs (inInfo), outPk = perMs (outInfo);
    say ("  IN: %d packet(s)/ms of up to %lu bytes, OUT: %d packet(s)/ms of up to %lu bytes\n", inPk, inInfo.MaximumBytesPerInterval, outPk, outInfo.MaximumBytesPerInterval);

    const int inCh = 12, outCh = 6, bps = 3;
    const int msPerXfer = 2, slots = 8;
    const int inPackets = inPk * msPerXfer;
    const ULONG inXfer = inInfo.MaximumBytesPerInterval * (ULONG) inPackets;
    const ULONG outXferMax = outInfo.MaximumBytesPerInterval * (ULONG) (outPk * msPerXfer * 2);   // room for catch-up

    std::vector<UCHAR> inBuf (inXfer * slots), outBuf (outXferMax * slots);
    WINUSB_ISOCH_BUFFER_HANDLE inH = nullptr, outH = nullptr;
    if (! WinUsb_RegisterIsochBuffer (h, inPipe, inBuf.data(), (ULONG) inBuf.size(), &inH)) { say ("  register IN buffer: %s\n", lastError().c_str()); return 5; }
    if (! WinUsb_RegisterIsochBuffer (h, outPipe, outBuf.data(), (ULONG) outBuf.size(), &outH)) { say ("  register OUT buffer: %s\n", lastError().c_str()); return 5; }

    std::vector<OVERLAPPED> inOv (slots), outOv (slots);
    std::vector<std::vector<USBD_ISO_PACKET_DESCRIPTOR>> desc (slots, std::vector<USBD_ISO_PACKET_DESCRIPTOR> ((size_t) inPackets));
    for (auto& o : inOv) { ZeroMemory (&o, sizeof (o)); o.hEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr); }
    for (auto& o : outOv) { ZeroMemory (&o, sizeof (o)); o.hEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr); }
    std::vector<bool> outBusy (slots, false);

    long long inFrames = 0, outFrames = 0, inErrors = 0, outErrors = 0, badPackets = 0, zeroPackets = 0;
    double phase = 0, inPeak = 0;
    int minPkt = 1 << 30, maxPkt = 0;

    auto submitIn = [&] (int s, bool cont)
    {
        ResetEvent (inOv[(size_t) s].hEvent);
        if (! WinUsb_ReadIsochPipeAsap (inH, (ULONG) s * inXfer, inXfer, cont, (ULONG) inPackets, desc[(size_t) s].data(), &inOv[(size_t) s])
            && GetLastError() != ERROR_IO_PENDING) { ++inErrors; if (inErrors < 5) say ("  IN submit: %s\n", lastError().c_str()); return false; }
        return true;
    };
    for (int s = 0; s < slots; ++s) submitIn (s, s > 0);

    const DWORD t0 = GetTickCount();
    int slot = 0, outSlot = 0;
    bool outStarted = false;
    while (GetTickCount() - t0 < (DWORD) (seconds * 1000.0))
    {
        DWORD got = 0;
        if (WaitForSingleObject (inOv[(size_t) slot].hEvent, 500) != WAIT_OBJECT_0) { ++inErrors; say ("  IN transfer timed out\n"); break; }
        if (! WinUsb_GetOverlappedResult (h, &inOv[(size_t) slot], &got, FALSE)) { ++inErrors; if (inErrors < 5) say ("  IN transfer: %s\n", lastError().c_str()); }

        // how many frames the DDJ delivered = how many it wants back (implicit feedback)
        long long frames = 0;
        for (int p = 0; p < inPackets; ++p)
        {
            const auto& d = desc[(size_t) slot][(size_t) p];
            if (d.Status != 0) ++badPackets;
            if (d.Length == 0) ++zeroPackets;
            minPkt = std::min (minPkt, (int) d.Length); maxPkt = std::max (maxPkt, (int) d.Length);
            frames += d.Length / (inCh * bps);
            const UCHAR* src = inBuf.data() + (size_t) slot * inXfer + d.Offset;
            for (ULONG b = 0; b + 2 < d.Length; b += 3)
            {
                const int v = (int) ((src[b] << 8) | (src[b + 1] << 16) | (src[b + 2] << 24)) >> 8;
                inPeak = std::max (inPeak, std::abs (v / 8388608.0));
            }
        }
        inFrames += frames;
        submitIn (slot, true);
        slot = (slot + 1) % slots;

        // send the same number of frames: 440 Hz at -18 dB on outputs 1/2 (MASTER) and 3/4 (HEADPHONES)
        if (frames > 0)
        {
            if (outBusy[(size_t) outSlot])
            {
                WaitForSingleObject (outOv[(size_t) outSlot].hEvent, 500);
                DWORD w = 0;
                if (! WinUsb_GetOverlappedResult (h, &outOv[(size_t) outSlot], &w, FALSE)) { ++outErrors; if (outErrors < 5) say ("  OUT transfer: %s\n", lastError().c_str()); }
                outBusy[(size_t) outSlot] = false;
            }
            const ULONG bytes = (ULONG) std::min<long long> (frames * outCh * bps, outXferMax);
            UCHAR* dst = outBuf.data() + (size_t) outSlot * outXferMax;
            for (ULONG f = 0; f < bytes / (outCh * bps); ++f)
            {
                const int v = (int) (std::sin (phase) * 0.125 * 8388607.0);
                phase += 2.0 * 3.14159265358979 * 440.0 / 44100.0;
                if (phase > 6.283185307) phase -= 6.283185307;
                for (int c = 0; c < outCh; ++c)
                {
                    const int s = c < 4 ? v : 0;
                    dst[(f * outCh + (ULONG) c) * 3 + 0] = (UCHAR) (s & 0xFF);
                    dst[(f * outCh + (ULONG) c) * 3 + 1] = (UCHAR) ((s >> 8) & 0xFF);
                    dst[(f * outCh + (ULONG) c) * 3 + 2] = (UCHAR) ((s >> 16) & 0xFF);
                }
            }
            ResetEvent (outOv[(size_t) outSlot].hEvent);
            if (! WinUsb_WriteIsochPipeAsap (outH, (ULONG) outSlot * outXferMax, bytes, outStarted, &outOv[(size_t) outSlot]) && GetLastError() != ERROR_IO_PENDING)
            { ++outErrors; if (outErrors < 5) say ("  OUT submit: %s\n", lastError().c_str()); outStarted = false; }
            else { outBusy[(size_t) outSlot] = true; outStarted = true; outFrames += bytes / (outCh * bps); }
            outSlot = (outSlot + 1) % slots;
        }
    }
    const double secs = (GetTickCount() - t0) / 1000.0;
    WinUsb_AbortPipe (h, inPipe); WinUsb_AbortPipe (h, outPipe);
    Sleep (50);
    WinUsb_UnregisterIsochBuffer (inH); WinUsb_UnregisterIsochBuffer (outH);
    for (auto& o : inOv) CloseHandle (o.hEvent);
    for (auto& o : outOv) CloseHandle (o.hEvent);
    WinUsb_SetCurrentAlternateSetting (h, 0);

    say ("\n  RESULT after %.1f s:\n", secs);
    say ("    DDJ input : %lld frames = %.1f frames/s (should be ~44100), packets %d..%d bytes, %lld empty, %lld with errors, %lld transfer errors\n",
         inFrames, inFrames / std::max (0.001, secs), minPkt == (1 << 30) ? 0 : minPkt, maxPkt, zeroPackets, badPackets, inErrors);
    say ("    DDJ output: %lld frames = %.1f frames/s, %lld transfer errors\n", outFrames, outFrames / std::max (0.001, secs), outErrors);
    say ("    loudest input level: %.3f (play something into the DDJ's mic/aux to see it move)\n", inPeak);
    return (inErrors == 0 && outErrors == 0 && inFrames > 0) ? 0 : 6;
}

int main (int argc, char** argv)
{
    char exe[MAX_PATH] = {};
    GetModuleFileNameA (nullptr, exe, MAX_PATH);
    std::string logPath = exe;
    logPath = logPath.substr (0, logPath.find_last_of ("\\/") + 1) + "ddj-usb-probe-log.txt";
    logFile = std::fopen (logPath.c_str(), "w");
    const double seconds = argc > 1 ? std::atof (argv[1]) : 6.0;

    say ("Vega DDJ-1000 direct USB probe\n==============================\n");
    SYSTEM_INFO si {}; GetNativeSystemInfo (&si);
    say ("Windows CPU: %s\n\n", si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "ARM64" : si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x64" : "other");

    const auto found = findDdj();
    if (found.empty()) { say ("No DDJ-1000 (USB 2B73:0020) found. Is it plugged in and switched on?\n"); if (logFile) std::fclose (logFile); return 1; }
    const Found* use = nullptr;
    for (auto& f : found)
    {
        say ("Found: %ls\n  driver: %ls\n  WinUSB path: %ls\n", f.hwid.c_str(), f.service.empty() ? L"(none)" : f.service.c_str(), f.path.empty() ? L"(none)" : f.path.c_str());
        if (! f.path.empty() && ! use) use = &f;
    }
    if (use == nullptr)
    {
        say ("\nThe DDJ-1000 isn't on WinUSB yet. Install WinUSB on it with Zadig (see the instructions), then run this again.\n");
        if (logFile) std::fclose (logFile);
        return 2;
    }

    HANDLE dev = CreateFileW (use->path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (dev == INVALID_HANDLE_VALUE) { say ("open: %s (close Vega and any other DJ app, then try again)\n", lastError().c_str()); return 2; }
    WINUSB_INTERFACE_HANDLE h = nullptr;
    if (! WinUsb_Initialize (dev, &h)) { say ("WinUsb_Initialize: %s\n", lastError().c_str()); CloseHandle (dev); return 2; }

    say ("\nUSB descriptors:\n");
    dumpConfig (h);

    // wake-up message from the Linux driver patch: vendor request, device-to-host, index 0x8003, no data
    say ("\nWake-up message (clears \"NO AUDIO DRIVER\" on the jog screens)...\n");
    WINUSB_SETUP_PACKET setup {};
    setup.RequestType = 0xC0; setup.Request = 0x00; setup.Value = 0; setup.Index = 0x8003; setup.Length = 0;
    ULONG done = 0;
    if (WinUsb_ControlTransfer (h, setup, nullptr, 0, &done, nullptr)) say ("  sent. Look at the jog screens now.\n");
    else say ("  FAILED: %s\n", lastError().c_str());

    int rc = 0;
    if (seconds > 0)
    {
        say ("\nTest tone: %.0f seconds of a quiet 440 Hz beep on MASTER and HEADPHONES (turn MASTER LEVEL down first)...\n", seconds);
        rc = streamTest (h, seconds);
    }
    WinUsb_Free (h);
    CloseHandle (dev);
    say ("\nDone (code %d). The log is in: %s\n", rc, logPath.c_str());
    say ("Please send this log, and say whether the jog screens changed and whether the beep was clean, choppy or silent.\n");
    if (logFile) std::fclose (logFile);
    std::puts ("\nPress Enter to close.");
    std::getchar();
    return rc;
}
#endif
