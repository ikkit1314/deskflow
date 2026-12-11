/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

/**
 * Starts the Deskflow GUI when the user logs in. The state lives in the OS,
 * not in the Deskflow settings file:
 *  - Windows: HKCU\Software\Microsoft\Windows\CurrentVersion\Run
 *  - macOS: ~/Library/LaunchAgents/<id>.login.plist (RunAtLoad)
 *  - Linux: ~/.config/autostart/<id>.desktop
 * Combined with "start the core with the GUI" (remembered automatically when the
 * core was running) the server or client connects again after every login.
 */
namespace deskflow::gui::login_item {

bool isEnabled();
bool setEnabled(bool enabled);

} // namespace deskflow::gui::login_item
