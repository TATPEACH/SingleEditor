#pragma once
#include <juce_core/juce_core.h>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <winioctl.h>
 #include <cstring>

namespace singleeditor::test
{
// Both directories belong to the caller's test root. A junction needs no symlink privilege.
inline bool createOwnedJunction(const juce::File& link, const juce::File& target, const juce::File& root)
{
    if (!link.isAChildOf(root) || !target.isAChildOf(root) || link.exists()
        || !target.isDirectory() || link.createDirectory().failed()) return false;

    const auto display = target.getFullPathName();
    const auto substitute = juce::String("\\??\\") + display;
    const auto substituteBytes = static_cast<USHORT>(substitute.length() * sizeof(wchar_t));
    const auto displayBytes = static_cast<USHORT>(display.length() * sizeof(wchar_t));
    juce::MemoryBlock buffer(static_cast<size_t>(20 + substituteBytes + displayBytes), true);
    auto* raw = static_cast<unsigned char*>(buffer.getData());
    const ULONG tag = IO_REPARSE_TAG_MOUNT_POINT;
    const USHORT length = static_cast<USHORT>(12 + substituteBytes + displayBytes);
    const USHORT displayOffset = static_cast<USHORT>(substituteBytes + sizeof(wchar_t));
    std::memcpy(raw, &tag, 4);
    std::memcpy(raw + 4, &length, 2);
    std::memcpy(raw + 10, &substituteBytes, 2);
    std::memcpy(raw + 12, &displayOffset, 2);
    std::memcpy(raw + 14, &displayBytes, 2);
    std::memcpy(raw + 16, substitute.toWideCharPointer(), substituteBytes);
    std::memcpy(raw + 16 + displayOffset, display.toWideCharPointer(), displayBytes);
    const auto handle = CreateFileW(link.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD returned = 0;
    const auto installed = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, raw, static_cast<DWORD>(buffer.getSize()),
                                          nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    return installed != FALSE;
}
}
#endif
