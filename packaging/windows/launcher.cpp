// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Ashutosh Das

// revelio.com, the command for Windows terminals. Typing "revelio" runs it before
// revelio.exe, as .com comes first in PATHEXT. revelio.exe is a windowed program, which
// the terminal neither waits for nor shows the output of. This starts it with the
// terminal's input and output, and waits: until it stops (help, a mistake, a file handed
// to a window already open), passing on its exit status, or until its window shows.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <string>

namespace {

HANDLE inheritable(DWORD which)
{
    const HANDLE handle = GetStdHandle(which);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE)
        return nullptr;
    HANDLE copy = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &copy, 0, TRUE,
                         DUPLICATE_SAME_ACCESS))
        return nullptr;
    return copy;
}

struct Search
{
    DWORD process;
    bool found;
};

BOOL CALLBACK findVisibleWindow(HWND window, LPARAM data)
{
    auto *search = reinterpret_cast<Search *>(data);
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner == search->process && IsWindowVisible(window)) {
        search->found = true;
        return FALSE; // found: stop looking
    }
    return TRUE;
}

// What follows the program name on the command line, exactly as typed.
const wchar_t *arguments()
{
    const wchar_t *line = GetCommandLineW();
    if (*line == L'"') {
        ++line;
        while (*line && *line != L'"')
            ++line;
        if (*line)
            ++line;
    } else {
        while (*line && *line != L' ' && *line != L'\t')
            ++line;
    }
    while (*line == L' ' || *line == L'\t')
        ++line;
    return line;
}

} // namespace

int wmain()
{
    std::wstring program(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, program.data(), DWORD(program.size()));
    if (length == 0 || length >= program.size())
        return 1;
    program.resize(length);
    const std::wstring::size_type dot = program.find_last_of(L'.');
    if (dot == std::wstring::npos)
        return 1;
    program.replace(dot, std::wstring::npos, L".exe"); // revelio.com -> revelio.exe

    std::wstring command = L"\"" + program + L"\" " + arguments();

    // Only the three standard handles go to the program, not whatever else can be inherited.
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof startup;
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = inheritable(STD_INPUT_HANDLE);
    startup.StartupInfo.hStdOutput = inheritable(STD_OUTPUT_HANDLE);
    startup.StartupInfo.hStdError = inheritable(STD_ERROR_HANDLE);
    HANDLE handles[3];
    DWORD count = 0;
    for (HANDLE handle : {startup.StartupInfo.hStdInput, startup.StartupInfo.hStdOutput, startup.StartupInfo.hStdError}) {
        bool listed = false;
        for (DWORD i = 0; i < count; ++i)
            listed = listed || handles[i] == handle;
        if (handle && !listed)
            handles[count++] = handle;
    }
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::string storage(size, '\0');
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    bool listReady = count > 0 && InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size)
                     && UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                                  count * sizeof(HANDLE), nullptr, nullptr);
    if (!listReady)
        startup.lpAttributeList = nullptr;
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                        startup.lpAttributeList ? EXTENDED_STARTUPINFO_PRESENT : 0, nullptr, nullptr,
                        &startup.StartupInfo, &process)) {
        std::fwprintf(stderr, L"revelio: %ls could not be started.\n", program.c_str());
        return 1;
    }
    CloseHandle(process.hThread);

    // Not WaitForInputIdle: it returns at once while the program has no message queue
    // yet, that is, while it is still reading its arguments.
    DWORD status = 0;
    for (;;) {
        if (WaitForSingleObject(process.hProcess, 50) == WAIT_OBJECT_0) {
            GetExitCodeProcess(process.hProcess, &status);
            break;
        }
        Search search{process.dwProcessId, false};
        EnumWindows(findVisibleWindow, reinterpret_cast<LPARAM>(&search));
        if (search.found)
            break; // the window is up; the program goes on without the terminal
    }
    CloseHandle(process.hProcess);
    return int(status);
}
