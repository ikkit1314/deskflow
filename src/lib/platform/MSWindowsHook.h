/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2011 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <stdint.h>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#define DESKFLOW_MSG_MARK WM_APP + 0x0011           // mark id; <unused>
#define DESKFLOW_MSG_KEY WM_APP + 0x0012            // vk code; key data
#define DESKFLOW_MSG_MOUSE_BUTTON WM_APP + 0x0013   // button msg; <unused>
#define DESKFLOW_MSG_MOUSE_WHEEL WM_APP + 0x0014    // delta; <unused>
#define DESKFLOW_MSG_MOUSE_MOVE WM_APP + 0x0015     // x; y
#define DESKFLOW_MSG_POST_WARP WM_APP + 0x0016      // <unused>; <unused>
#define DESKFLOW_MSG_PRE_WARP WM_APP + 0x0017       // x; y
#define DESKFLOW_MSG_SCREEN_SAVER WM_APP + 0x0018   // activated; <unused>
#define DESKFLOW_MSG_DEBUG WM_APP + 0x0019          // data, data
#define DESKFLOW_MSG_INJECTED_INPUT WM_APP + 0x001A // <unused>; <unused>
#define DESKFLOW_MSG_INPUT_FIRST DESKFLOW_MSG_KEY
#define DESKFLOW_MSG_INPUT_LAST DESKFLOW_MSG_PRE_WARP
#define DESKFLOW_HOOK_LAST_MSG DESKFLOW_MSG_INJECTED_INPUT

#define DESKFLOW_HOOK_FAKE_INPUT_VIRTUAL_KEY VK_CANCEL
#define DESKFLOW_HOOK_FAKE_INPUT_SCANCODE 0

enum EHookResult
{
  kHOOK_FAILED,
  kHOOK_OKAY,
  kHOOK_OKAY_LL
};

enum EHookMode
{
  kHOOK_DISABLE,
  kHOOK_WATCH_JUMP_ZONE,
  kHOOK_RELAY_EVENTS
};

//! Loads and provides functions for the Windows hook
class MSWindowsHook
{
public:
  MSWindowsHook() = default;
  ~MSWindowsHook();

  void loadLibrary();

  int init(DWORD threadID);

  int cleanup();

  void setSides(uint32_t sides);
  uint32_t getSides();

  void setZone(int32_t x, int32_t y, int32_t w, int32_t h, int32_t jumpZoneSize);

  void setMode(EHookMode mode);

  //! Treat input injected by other programs (e.g. remote desktop) as local
  /*!
  When enabled, injected input never triggers a computer switch and is never
  relayed to a client. If an injected click or scroll arrives while a client
  is active, the hook asks the server to switch back to this computer;
  injected keys are just dropped then.
  */
  static void setIgnoreInjectedInput(bool ignore);

  //! Copy the hook's physical key state; false until it has observed an event.
  static bool getPhysicalKeyState(BYTE keys[256]);

  //! Forget which keys the hook thinks are down (e.g. after a desktop switch).
  static void resetKeyState();

  static EHookResult install();

  static int uninstall();

  //! Move the low-level hooks to the front of the hook chain
  /*!
  Windows calls the most recently installed low-level hook first. A program
  that installs its own hook later, like a full-screen remote desktop client,
  can swallow input before we see it. Installing ours again puts it first.
  */
  static void moveToFront();

  static int installScreenSaver();

  static int uninstallScreenSaver();
};
