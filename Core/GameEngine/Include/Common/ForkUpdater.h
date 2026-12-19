/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// FILE: ForkUpdater.h ////////////////////////////////////////////////////
// GeneralsX @feature ClaudeCode 18/12/2026 The fork updates itself from its own
// GitHub releases: everyone in a match needs the same build, so a friend who
// starts an old one gets the new one without downloading it by hand.
//
// A session checks for a newer fork release, downloads the package for this
// platform in the background and verifies it against GitHub's SHA-256 digest.
// The files are only swapped in while the game is not running: when it quits
// (or the player clicks "restart to update") and, if that did not happen, at
// the next start. Windows replaces the files next to the exe, macOS swaps the
// .app bundle, the Flatpak reinstalls its bundle through flatpak-spawn.

#pragma once

#ifdef SAGE_UPDATE_CHECK

#include <string>

namespace ForkUpdater
{
	enum State
	{
		STATE_IDLE,         ///< not started, or this build does not update itself
		STATE_CHECKING,
		STATE_UP_TO_DATE,
		STATE_DOWNLOADING,
		STATE_READY,        ///< staged; installs on quit
		STATE_MANUAL,       ///< newer release exists but cannot be installed here
		STATE_FAILED
	};

	// Call right after the memory manager is up, before anything opens game files.
	// Installs an update a previous session staged and runs the new build.
	// Returns true when it did; exitCode then holds the new build's exit code.
	bool installAtStartup(int argc, char **argv, int *exitCode);

	// Starts the background check and download (once per session).
	void start();

	State state();
	const char *latestTag();
	int progressPercent();

	// The player asked to restart into the staged update.
	void requestRestart();

	// Call after GameMain returned, with the window gone. Installs a staged
	// update and, when a restart was requested, runs the new build.
	// Returns the exit code to use.
	int finishAtExit(int exitCode);

	const char *releasesPage();

	// Pure helpers, exposed for tests.
	bool isNewerRelease(const char *remoteTag, const char *localTag);
	bool findAsset(const std::string &json, const char *assetName, std::string *url, std::string *sha256Hex);
	bool extractString(const std::string &json, const char *key, std::string *value, size_t from = 0, size_t *foundAt = nullptr);
}

#endif // SAGE_UPDATE_CHECK
