// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "common/CursorDiagnostics.h"

#include <cstdio>

#if defined(_WIN32)
#include <windows.h>
#ifndef CURSOR_SUPPRESSED
#define CURSOR_SUPPRESSED 0x00000002
#endif
#elif defined(__APPLE__)
#include <ApplicationServices/ApplicationServices.h>
#endif

namespace deskflow::cursor {

namespace {

void addCause(std::string &causes, const char *cause)
{
  if (!causes.empty())
    causes += "; ";
  causes += cause;
}

#if defined(_WIN32)
std::string foregroundProcessName()
{
  HWND window = GetForegroundWindow();
  if (window == nullptr)
    return "none";
  DWORD pid = 0;
  GetWindowThreadProcessId(window, &pid);
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (process == nullptr)
    return "pid " + std::to_string(pid);
  char path[MAX_PATH] = {};
  DWORD size = MAX_PATH;
  std::string name = "pid " + std::to_string(pid);
  if (QueryFullProcessImageNameA(process, 0, path, &size)) {
    name = path;
    if (const auto slash = name.find_last_of("\\/"); slash != std::string::npos)
      name = name.substr(slash + 1);
  }
  CloseHandle(process);
  return name;
}

std::string inputDesktopName()
{
  HDESK desk = OpenInputDesktop(0, FALSE, GENERIC_READ);
  if (desk == nullptr)
    return "unavailable";
  char name[256] = {};
  DWORD needed = 0;
  std::string result = "unknown";
  if (GetUserObjectInformationA(desk, UOI_NAME, name, sizeof(name), &needed))
    result = name;
  CloseDesktop(desk);
  return result;
}
#endif

} // namespace

Snapshot capture()
{
  Snapshot snapshot;

#if defined(_WIN32)
  CURSORINFO info{};
  info.cbSize = sizeof(info);
  const bool gotInfo = GetCursorInfo(&info) != 0;
  const bool showing = gotInfo && (info.flags & CURSOR_SHOWING) != 0;
  const bool suppressed = gotInfo && (info.flags & CURSOR_SUPPRESSED) != 0;
  const bool mousePresent = GetSystemMetrics(SM_MOUSEPRESENT) != 0;
  const int mouseButtons = GetSystemMetrics(SM_CMOUSEBUTTONS);
  MOUSEKEYS mouseKeys{};
  mouseKeys.cbSize = sizeof(mouseKeys);
  const bool gotMouseKeys = SystemParametersInfoA(SPI_GETMOUSEKEYS, mouseKeys.cbSize, &mouseKeys, 0) != 0;
  const bool mouseKeysOn = gotMouseKeys && (mouseKeys.dwFlags & MKF_MOUSEKEYSON) != 0;
  const bool onMonitor = gotInfo && MonitorFromPoint(info.ptScreenPos, MONITOR_DEFAULTTONULL) != nullptr;
  const auto desktop = inputDesktopName();
  const auto foreground = foregroundProcessName();

  snapshot.known = gotInfo;
  snapshot.visible = showing;
  if (!gotInfo) {
    addCause(snapshot.causes, "GetCursorInfo failed");
  } else if (!showing) {
    if (suppressed)
      addCause(snapshot.causes, "Windows suppressed the cursor because the last input was touch or pen (CURSOR_SUPPRESSED)");
    if (!mousePresent && !mouseKeysOn)
      addCause(snapshot.causes, "Windows reports no mouse and MouseKeys is off, so it hides the cursor");
    if (desktop != "Default")
      addCause(snapshot.causes, "the input desktop is not Default (UAC prompt, lock screen or sign-in screen)");
    if (!onMonitor)
      addCause(snapshot.causes, "the cursor position is outside every monitor");
    if (snapshot.causes.empty())
      addCause(snapshot.causes, "no system-level cause found; the cursor display counter is probably below zero "
                                "(Deskflow or the foreground app called ShowCursor(FALSE))");
  }

  char details[512];
  std::snprintf(
      details, sizeof(details),
      "flags=0x%lx, pos=%ld,%ld, on monitor=%s, mouse present=%s, mouse buttons=%d, MouseKeys=%s, "
      "input desktop=%s, foreground=%s",
      gotInfo ? static_cast<unsigned long>(info.flags) : 0UL, gotInfo ? info.ptScreenPos.x : 0L,
      gotInfo ? info.ptScreenPos.y : 0L, onMonitor ? "yes" : "no", mousePresent ? "yes" : "no", mouseButtons,
      gotMouseKeys ? (mouseKeysOn ? "on" : "off") : "unknown", desktop.c_str(), foreground.c_str()
  );
  snapshot.details = details;

#elif defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  // CGCursorIsVisible は非推奨で、別プロセスから呼ぶと見えていても false を返すことがある。
  const bool visible = CGCursorIsVisible();
#pragma clang diagnostic pop
  CGPoint location = CGPointZero;
  if (CGEventRef event = CGEventCreate(nullptr); event != nullptr) {
    location = CGEventGetLocation(event);
    CFRelease(event);
  }
  uint32_t displays = 0;
  CGGetDisplaysWithPoint(location, 0, nullptr, &displays);
  const bool asleep = CGDisplayIsAsleep(CGMainDisplayID());

  snapshot.known = true;
  snapshot.visible = visible;
  if (!visible) {
    if (displays == 0)
      addCause(snapshot.causes, "the cursor position is outside every display");
    if (asleep)
      addCause(snapshot.causes, "the main display is asleep");
    if (snapshot.causes.empty())
      addCause(snapshot.causes, "CGCursorIsVisible returned false (unreliable outside the process that hid it)");
  }

  char details[256];
  std::snprintf(
      details, sizeof(details), "CGCursorIsVisible=%s, pos=%.0f,%.0f, displays at cursor=%u, main display asleep=%s",
      visible ? "yes" : "no", location.x, location.y, displays, asleep ? "yes" : "no"
  );
  snapshot.details = details;

#else
  snapshot.details = "cursor state is not available on this platform";
#endif

  return snapshot;
}

} // namespace deskflow::cursor
