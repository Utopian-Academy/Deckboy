// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Is this the name of this computer, or of the one behind one of its network
// drives (Z: is \\server\share)? Read from this computer's own list: the
// server isn't asked. Windows only; elsewhere a drive is a folder.

#include <string>

#include "core/known_computers.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace deckboy::platform {

#if defined(_WIN32)
inline std::string utf8FromWide(const wchar_t* text) {
  const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (bytes <= 1) return {};
  std::string out(static_cast<std::size_t>(bytes), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), bytes, nullptr, nullptr);
  out.resize(static_cast<std::size_t>(bytes - 1));
  return out;
}

inline bool ownOrBehindANetworkDrive(const std::string& name) {
  wchar_t own[MAX_COMPUTERNAME_LENGTH + 1] {};
  DWORD ownSize = MAX_COMPUTERNAME_LENGTH + 1;
  if (::GetComputerNameW(own, &ownSize) && computers::lower(utf8FromWide(own)) == name) return true;
  using GetConnection = DWORD(WINAPI*)(LPCWSTR, LPWSTR, LPDWORD);
  static const HMODULE library = ::LoadLibraryW(L"mpr.dll");
  static const GetConnection connection =
    library ? reinterpret_cast<GetConnection>(reinterpret_cast<void*>(::GetProcAddress(library, "WNetGetConnectionW"))) : nullptr;
  if (!connection) return false;
  for (wchar_t letter = L'A'; letter <= L'Z'; ++letter) {
    const wchar_t drive[] = {letter, L':', 0};
    wchar_t share[1024] {};
    DWORD size = 1024;
    const DWORD answer = connection(drive, share, &size);
    if (answer != NO_ERROR && answer != ERROR_CONNECTION_UNAVAIL) continue;
    for (const auto& found : computers::computersIn(utf8FromWide(share))) {
      if (found.name == name) return true;
    }
  }
  return false;
}
#else
inline bool ownOrBehindANetworkDrive(const std::string&) { return false; }
#endif

}  // namespace deckboy::platform
