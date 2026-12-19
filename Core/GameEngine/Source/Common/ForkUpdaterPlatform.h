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

// FILE: ForkUpdaterPlatform.h ////////////////////////////////////////////
// GeneralsX @feature ClaudeCode 18/12/2026 What ForkUpdater needs from each
// platform: where the game lives, which release asset fits, how to unpack,
// swap in and start the new build. Paths are UTF-8.

#pragma once

#ifdef SAGE_UPDATE_CHECK

#include <stdio.h>
#include <string>

namespace ForkUpdaterPlatform
{
	// Remembers the exe, working folder and arguments for the relaunch.
	void captureLaunch(int argc, char **argv);

	// Release asset for this platform, or nullptr when this install cannot update itself.
	const char *assetName();

	// Folder that holds a downloaded and unpacked update. With create, makes it
	// and proves it is writable. False when this install has no such folder.
	bool stagingDir(std::string *dir, bool create);

	// Whether this install can swap in a new build at all (Flatpak: host access).
	bool canInstall();

	// Turns the verified download into the staged package inside dir.
	bool unpack(const std::string &download, const std::string &dir);

	// Swaps the staged package in. Removes the staging folder either way, so a
	// broken package is downloaded again rather than retried at every start.
	bool install(const std::string &dir);

	// Removes a staged update that is no longer wanted.
	void discard(const std::string &dir);

	// Starts the new build with the original arguments and returns its exit
	// code; on POSIX it replaces this process. Returns fallback on failure.
	int relaunch(int fallback);

	// Deletes files an earlier install could not remove while they were in use.
	void cleanupLeftovers();

	FILE *openFile(const std::string &path, const char *mode);
	bool removeFile(const std::string &path);
}

#endif // SAGE_UPDATE_CHECK
