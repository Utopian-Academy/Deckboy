// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Deckboy Contributors
// This file is part of Deckboy, a cue deck for live events.
// See LICENSE for details.

#include "platform/card_users.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <tlhelp32.h>

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <map>
#include <thread>
#include <utility>

namespace deckboy::platform {

namespace {

std::string narrowName(const wchar_t* text) {
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (bytes <= 1) return {};
  std::string out(static_cast<std::size_t>(bytes), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), bytes, nullptr, nullptr);
  out.resize(static_cast<std::size_t>(bytes) - 1);
  return out;
}

std::map<unsigned long, std::string> runningPrograms() {
  std::map<unsigned long, std::string> names;
  HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (all == INVALID_HANDLE_VALUE) return names;
  PROCESSENTRY32W one {};
  one.dwSize = sizeof(one);
  for (BOOL more = Process32FirstW(all, &one); more; more = Process32NextW(all, &one)) {
    std::string name = narrowName(one.szExeFile);
    if (name.size() > 4 && _stricmp(name.c_str() + name.size() - 4, ".exe") == 0) name.resize(name.size() - 4);
    names[one.th32ProcessID] = std::move(name);
  }
  CloseHandle(all);
  return names;
}

// "pid_22172_luid_0x00000000_0x0000E5D7_phys_0_eng_0_engtype_3D"
bool readInstance(const wchar_t* text, unsigned long& pid, std::string& engine) {
  if (std::wcsncmp(text, L"pid_", 4) != 0) return false;
  pid = std::wcstoul(text + 4, nullptr, 10);
  const wchar_t* type = std::wcsstr(text, L"engtype_");
  engine = type ? narrowName(type + 8) : std::string();
  return pid != 0;
}

}  // namespace

CardWatch::CardWatch() {
  PDH_HQUERY query = nullptr;
  if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return;
  PDH_HCOUNTER counter = nullptr;
  if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) != ERROR_SUCCESS ||
      PdhCollectQueryData(query) != ERROR_SUCCESS) {
    PdhCloseQuery(query);
    return;
  }
  query_ = query;
  counter_ = counter;
}

CardWatch::~CardWatch() {
  if (query_) PdhCloseQuery(static_cast<PDH_HQUERY>(query_));
}

std::vector<CardUser> CardWatch::sinceLast() {
  std::vector<CardUser> users;
  if (!query_ || PdhCollectQueryData(static_cast<PDH_HQUERY>(query_)) != ERROR_SUCCESS) return users;
  const auto read = [&](DWORD& bytes, DWORD& count, PDH_FMT_COUNTERVALUE_ITEM_W* into) {
    return PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(counter_), PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                        &bytes, &count, into);
  };
  DWORD bytes = 0, count = 0;
  if (read(bytes, count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bytes == 0) return users;
  std::vector<unsigned char> room(bytes);
  auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(room.data());
  if (read(bytes, count, items) != ERROR_SUCCESS) return users;
  // A program can hold the same kind of engine through several contexts.
  std::map<std::pair<unsigned long, std::string>, double> perEngine;
  for (DWORD i = 0; i < count; ++i) {
    unsigned long pid = 0;
    std::string engine;
    const DWORD status = items[i].FmtValue.CStatus;
    if ((status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA) && items[i].FmtValue.doubleValue > 0.0 &&
        readInstance(items[i].szName, pid, engine)) {
      perEngine[{pid, engine}] += items[i].FmtValue.doubleValue;
    }
  }
  std::map<unsigned long, CardUser> busiest;
  for (const auto& [key, percent] : perEngine) {
    CardUser& user = busiest[key.first];
    if (percent > user.percent) user = {key.first, {}, percent, key.second};
  }
  const std::map<unsigned long, std::string> names = runningPrograms();
  for (auto& [pid, user] : busiest) {
    const auto name = names.find(pid);
    if (name == names.end()) continue;   // gone since
    user.program = name->second;
    users.push_back(std::move(user));
  }
  std::sort(users.begin(), users.end(), [](const CardUser& a, const CardUser& b) { return a.percent > b.percent; });
  return users;
}

CardUser busiestOtherProgram(double seconds, double leastPercent) {
  CardWatch watch;
  if (!watch.ok()) return {};
  std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
  for (const CardUser& user : watch.sinceLast()) {
    if (user.percent < leastPercent) break;
    if (user.pid == GetCurrentProcessId() || user.program == "dwm" || user.program == "System") continue;
    return user;
  }
  return {};
}

}  // namespace deckboy::platform

#else

namespace deckboy::platform {
CardWatch::CardWatch() = default;
CardWatch::~CardWatch() = default;
std::vector<CardUser> CardWatch::sinceLast() { return {}; }
CardUser busiestOtherProgram(double, double) { return {}; }
}  // namespace deckboy::platform

#endif
