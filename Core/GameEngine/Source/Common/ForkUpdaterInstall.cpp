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

// FILE: ForkUpdaterInstall.cpp ///////////////////////////////////////////
// GeneralsX @feature ClaudeCode 18/12/2026 Per-platform half of the fork's
// self-update: unpack, swap in and relaunch. See ForkUpdaterPlatform.h.
//
// Windows: the zip is unpacked next to the exe into .gxupdate\files. Running
// files cannot be overwritten but can be renamed, so each one is renamed to
// *.gxold-<n> and the new one moved in; leftovers go at the next start. The
// relaunched build runs as a child that this process waits for, so launchers
// that wait for the game (GeneralsX-KeepLogin.ps1) still see one run.
// macOS: ditto unpacks the zip beside the .app, which is then swapped whole.
// Linux: only the Flatpak updates itself, by reinstalling the bundle on the
// host through flatpak-spawn (needs --talk-name=org.freedesktop.Flatpak).

#ifdef SAGE_UPDATE_CHECK

#include "ForkUpdaterPlatform.h"

#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

namespace
{
void say(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	fputs("[ForkUpdater] ", stderr);
	vfprintf(stderr, fmt, args);
	fputc('\n', stderr);
	fflush(stderr);
	va_end(args);
}
} // namespace

#if defined(_WIN32)
// ===========================================================================
// Windows
// ===========================================================================
#include <windows.h>
// The engine has its own Byte type; keep zlib's out of its way.
#define Byte zlib_Byte
#include <zlib.h>
#undef Byte

#include "GameClient/ClientInstance.h"

namespace
{
std::wstring s_exePath;
std::wstring s_workDir;
std::wstring s_commandLine;

std::wstring widen(const std::string &text)
{
	if (text.empty())
		return std::wstring();
	const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
	std::wstring out(size, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), &out[0], size);
	return out;
}

std::string narrow(const std::wstring &text)
{
	if (text.empty())
		return std::string();
	const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
	std::string out(size, '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), &out[0], size, nullptr, nullptr);
	return out;
}

std::wstring rootDir()
{
	const size_t slash = s_exePath.find_last_of(L"\\/");
	return slash == std::wstring::npos ? std::wstring(L".") : s_exePath.substr(0, slash);
}

bool exists(const std::wstring &path)
{
	return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

void makeParents(const std::wstring &path)
{
	for (size_t pos = path.find_first_of(L"\\/", 3); pos != std::wstring::npos; pos = path.find_first_of(L"\\/", pos + 1))
		CreateDirectoryW(path.substr(0, pos).c_str(), nullptr);
}

void listFiles(const std::wstring &dir, const std::wstring &prefix, std::vector<std::wstring> *out)
{
	WIN32_FIND_DATAW data;
	HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
	if (find == INVALID_HANDLE_VALUE)
		return;
	do
	{
		const std::wstring name = data.cFileName;
		if (name == L"." || name == L"..")
			continue;
		if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			listFiles(dir + L"\\" + name, prefix + name + L"\\", out);
		else
			out->push_back(prefix + name);
	} while (FindNextFileW(find, &data));
	FindClose(find);
}

void removeTree(const std::wstring &dir)
{
	WIN32_FIND_DATAW data;
	HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
	if (find != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring name = data.cFileName;
			if (name == L"." || name == L"..")
				continue;
			const std::wstring path = dir + L"\\" + name;
			if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				removeTree(path);
			else
			{
				SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
				DeleteFileW(path.c_str());
			}
		} while (FindNextFileW(find, &data));
		FindClose(find);
	}
	RemoveDirectoryW(dir.c_str());
}

// --- zip ------------------------------------------------------------------
// Enough of the format for the release zip: stored and deflated entries, no
// zip64, no encryption.
uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }

bool safeEntryName(const std::string &name)
{
	if (name.empty() || name[0] == '/' || name[0] == '\\' || name.find(':') != std::string::npos)
		return false;
	return name.find("..") == std::string::npos;
}

bool extractEntry(FILE *zip, uint32_t localOffset, uint16_t method, uint32_t packed, uint32_t size, uint32_t crc, const std::wstring &target)
{
	unsigned char local[30];
	if (fseek(zip, (long)localOffset, SEEK_SET) != 0 || fread(local, 1, 30, zip) != 30 || le32(local) != 0x04034b50)
		return false;
	if (fseek(zip, (long)(localOffset + 30 + le16(local + 26) + le16(local + 28)), SEEK_SET) != 0)
		return false;

	makeParents(target);
	FILE *out = _wfopen(target.c_str(), L"wb");
	if (!out)
		return false;

	std::vector<unsigned char> in(1 << 16);
	std::vector<unsigned char> buffer(1 << 16);
	uLong check = crc32(0L, Z_NULL, 0);
	uint32_t written = 0;
	bool ok = true;
	z_stream zs;
	memset(&zs, 0, sizeof(zs));
	if (method == 8 && inflateInit2(&zs, -MAX_WBITS) != Z_OK)
		ok = false;

	uint32_t left = packed;
	int zret = Z_OK;
	while (ok && left > 0 && zret != Z_STREAM_END)
	{
		const size_t want = left < in.size() ? left : in.size();
		if (fread(in.data(), 1, want, zip) != want)
		{
			ok = false;
			break;
		}
		left -= (uint32_t)want;
		if (method == 0)
		{
			check = crc32(check, in.data(), (uInt)want);
			written += (uint32_t)want;
			ok = fwrite(in.data(), 1, want, out) == want;
			continue;
		}
		zs.next_in = in.data();
		zs.avail_in = (uInt)want;
		do
		{
			zs.next_out = buffer.data();
			zs.avail_out = (uInt)buffer.size();
			zret = inflate(&zs, Z_NO_FLUSH);
			if (zret != Z_OK && zret != Z_STREAM_END)
			{
				ok = false;
				break;
			}
			const size_t got = buffer.size() - zs.avail_out;
			check = crc32(check, buffer.data(), (uInt)got);
			written += (uint32_t)got;
			if (fwrite(buffer.data(), 1, got, out) != got)
				ok = false;
		} while (ok && zs.avail_out == 0 && zret != Z_STREAM_END);
	}
	if (method == 8)
		inflateEnd(&zs);
	if (fclose(out) != 0)
		ok = false;
	return ok && written == size && (uint32_t)check == crc;
}

bool unzipTo(const std::wstring &zipPath, const std::wstring &dir)
{
	FILE *zip = _wfopen(zipPath.c_str(), L"rb");
	if (!zip)
		return false;
	fseek(zip, 0, SEEK_END);
	const long size = ftell(zip);
	const long tailSize = size < 65557 ? size : 65557;
	std::vector<unsigned char> tail(tailSize);
	bool ok = tailSize >= 22 && fseek(zip, size - tailSize, SEEK_SET) == 0 && fread(tail.data(), 1, tailSize, zip) == (size_t)tailSize;
	long eocd = -1;
	for (long i = tailSize - 22; ok && i >= 0; --i)
	{
		if (le32(&tail[i]) == 0x06054b50)
		{
			eocd = i;
			break;
		}
	}
	if (eocd < 0)
	{
		fclose(zip);
		return false;
	}
	const uint16_t count = le16(&tail[eocd + 10]);
	const uint32_t cdSize = le32(&tail[eocd + 12]);
	const uint32_t cdOffset = le32(&tail[eocd + 16]);
	std::vector<unsigned char> cd(cdSize);
	ok = count != 0xffff && cdOffset != 0xffffffff && fseek(zip, (long)cdOffset, SEEK_SET) == 0 && fread(cd.data(), 1, cdSize, zip) == cdSize;

	size_t p = 0;
	for (uint16_t i = 0; ok && i < count; ++i)
	{
		if (p + 46 > cd.size() || le32(&cd[p]) != 0x02014b50)
		{
			ok = false;
			break;
		}
		const uint16_t flags = le16(&cd[p + 8]);
		const uint16_t method = le16(&cd[p + 10]);
		const uint32_t crc = le32(&cd[p + 16]);
		const uint32_t packed = le32(&cd[p + 20]);
		const uint32_t unpacked = le32(&cd[p + 24]);
		const uint16_t nameLen = le16(&cd[p + 28]);
		const uint16_t extraLen = le16(&cd[p + 30]);
		const uint16_t commentLen = le16(&cd[p + 32]);
		const uint32_t localOffset = le32(&cd[p + 42]);
		if (p + 46 + nameLen > cd.size())
		{
			ok = false;
			break;
		}
		const std::string name(reinterpret_cast<const char *>(&cd[p + 46]), nameLen);
		p += 46 + nameLen + extraLen + commentLen;

		if (!safeEntryName(name) || (flags & 1) || (method != 0 && method != 8))
		{
			say("refusing zip entry %s", name.c_str());
			ok = false;
			break;
		}
		std::wstring target = dir + L"\\" + widen(name);
		for (wchar_t &c : target)
			if (c == L'/')
				c = L'\\';
		if (name.back() == '/')
		{
			makeParents(target);
			continue;
		}
		if (!extractEntry(zip, localOffset, method, packed, unpacked, crc, target))
		{
			say("cannot unpack %s", name.c_str());
			ok = false;
		}
	}
	fclose(zip);
	return ok;
}
} // namespace

void ForkUpdaterPlatform::captureLaunch(int, char **)
{
	std::wstring path(MAX_PATH, L'\0');
	for (;;)
	{
		const DWORD got = GetModuleFileNameW(nullptr, &path[0], (DWORD)path.size());
		if (got < path.size())
		{
			path.resize(got);
			break;
		}
		path.resize(path.size() * 2);
	}
	s_exePath = path;
	const DWORD cwdSize = GetCurrentDirectoryW(0, nullptr);
	s_workDir.assign(cwdSize, L'\0');
	s_workDir.resize(GetCurrentDirectoryW(cwdSize, &s_workDir[0]));
	s_commandLine = GetCommandLineW();
}

const char *ForkUpdaterPlatform::assetName()
{
#if defined(_M_X64) || defined(__x86_64__)
	return "windows-x64-GeneralsXZH.zip";
#else
	return nullptr;
#endif
}

bool ForkUpdaterPlatform::stagingDir(std::string *dir, bool create)
{
	if (s_exePath.empty())
		return false;
	const std::wstring path = rootDir() + L"\\.gxupdate";
	if (create)
	{
		// A game folder under Program Files is not writable without admin rights.
		CreateDirectoryW(path.c_str(), nullptr);
		const std::wstring probe = path + L"\\probe";
		HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
		if (file == INVALID_HANDLE_VALUE)
			return false;
		CloseHandle(file);
		SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_HIDDEN);
	}
	else if (!exists(path))
		return false;
	*dir = narrow(path);
	return true;
}

bool ForkUpdaterPlatform::canInstall()
{
	return true;
}

bool ForkUpdaterPlatform::unpack(const std::string &download, const std::string &dir)
{
	const std::wstring files = widen(dir) + L"\\files";
	removeTree(files);
	CreateDirectoryW(files.c_str(), nullptr);
	if (unzipTo(widen(download), files) && exists(files + L"\\GeneralsXZH.exe"))
		return true;
	removeTree(files);
	return false;
}

bool ForkUpdaterPlatform::install(const std::string &dir)
{
	const std::wstring staging = widen(dir);
	const std::wstring files = staging + L"\\files";
	const std::wstring root = rootDir();
	std::vector<std::wstring> names;
	listFiles(files, std::wstring(), &names);

	struct Swap
	{
		std::wstring target;
		std::wstring old;
	};
	std::vector<Swap> done;
	wchar_t suffix[32];
	swprintf(suffix, 32, L".gxold-%lu", (unsigned long)GetTickCount());
	bool ok = !names.empty();
	for (size_t i = 0; ok && i < names.size(); ++i)
	{
		Swap swap;
		swap.target = root + L"\\" + names[i];
		makeParents(swap.target);
		if (exists(swap.target))
		{
			swap.old = swap.target + suffix;
			if (!MoveFileExW(swap.target.c_str(), swap.old.c_str(), 0))
			{
				say("cannot move %s aside (error %lu)", narrow(names[i]).c_str(), GetLastError());
				ok = false;
				break;
			}
		}
		if (!MoveFileExW((files + L"\\" + names[i]).c_str(), swap.target.c_str(), MOVEFILE_COPY_ALLOWED))
		{
			say("cannot place %s (error %lu)", narrow(names[i]).c_str(), GetLastError());
			if (!swap.old.empty())
				MoveFileExW(swap.old.c_str(), swap.target.c_str(), 0);
			ok = false;
			break;
		}
		done.push_back(swap);
	}

	if (!ok)
	{
		for (size_t i = done.size(); i-- > 0;)
		{
			DeleteFileW(done[i].target.c_str());
			if (!done[i].old.empty())
				MoveFileExW(done[i].old.c_str(), done[i].target.c_str(), 0);
		}
	}
	else
	{
		// The running exe and its DLLs stay until the next start removes them.
		for (const Swap &swap : done)
			if (!swap.old.empty())
				DeleteFileW(swap.old.c_str());
	}
	removeTree(staging);
	say(ok ? "installed %u files" : "install failed, kept the old build (%u files)", (unsigned)names.size());
	return ok;
}

void ForkUpdaterPlatform::discard(const std::string &dir)
{
	removeTree(widen(dir));
}

int ForkUpdaterPlatform::relaunch(int fallback)
{
	// The new build must be able to take the single-instance mutex.
	rts::ClientInstance::shutdown();

	std::wstring commandLine = s_commandLine;
	STARTUPINFOW startup;
	memset(&startup, 0, sizeof(startup));
	startup.cb = sizeof(startup);
	// Logs redirected by a launcher keep going into the same place.
	startup.dwFlags = STARTF_USESTDHANDLES;
	startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
	PROCESS_INFORMATION process;
	if (!CreateProcessW(s_exePath.c_str(), &commandLine[0], nullptr, nullptr, TRUE, 0, nullptr,
			s_workDir.empty() ? nullptr : s_workDir.c_str(), &startup, &process))
	{
		say("cannot start the new build (error %lu)", GetLastError());
		return fallback;
	}
	CloseHandle(process.hThread);
	WaitForSingleObject(process.hProcess, INFINITE);
	DWORD code = (DWORD)fallback;
	GetExitCodeProcess(process.hProcess, &code);
	CloseHandle(process.hProcess);
	return (int)code;
}

void ForkUpdaterPlatform::cleanupLeftovers()
{
	const std::wstring root = rootDir();
	WIN32_FIND_DATAW data;
	const std::wstring dirs[] = { root, root + L"\\fonts" };
	for (const std::wstring &dir : dirs)
	{
		HANDLE find = FindFirstFileW((dir + L"\\*.gxold-*").c_str(), &data);
		if (find == INVALID_HANDLE_VALUE)
			continue;
		do
		{
			DeleteFileW((dir + L"\\" + data.cFileName).c_str());
		} while (FindNextFileW(find, &data));
		FindClose(find);
	}
}

FILE *ForkUpdaterPlatform::openFile(const std::string &path, const char *mode)
{
	return _wfopen(widen(path).c_str(), widen(mode).c_str());
}

bool ForkUpdaterPlatform::removeFile(const std::string &path)
{
	return DeleteFileW(widen(path).c_str()) != 0;
}

#else
// ===========================================================================
// macOS and Linux
// ===========================================================================
#include <ftw.h>
#include <limits.h>
#include <spawn.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

extern char **environ;

namespace
{
std::vector<std::string> s_args;

int removeEntry(const char *path, const struct stat *, int, struct FTW *)
{
	return remove(path);
}

void removeTree(const std::string &path)
{
	nftw(path.c_str(), removeEntry, 16, FTW_DEPTH | FTW_PHYS);
}

int run(const std::vector<std::string> &command)
{
	std::vector<char *> argv;
	for (const std::string &arg : command)
		argv.push_back(const_cast<char *>(arg.c_str()));
	argv.push_back(nullptr);
	pid_t pid = 0;
	if (posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
		return -1;
	int status = 0;
	while (waitpid(pid, &status, 0) < 0)
	{
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

[[noreturn]] void replaceProcess(const std::vector<std::string> &command)
{
	std::vector<char *> argv;
	for (const std::string &arg : command)
		argv.push_back(const_cast<char *>(arg.c_str()));
	argv.push_back(nullptr);
	execv(argv[0], argv.data());
	say("cannot start %s", argv[0]);
	_exit(1);
}

bool isFile(const std::string &path)
{
	struct stat info;
	return stat(path.c_str(), &info) == 0;
}

#if defined(__APPLE__)
std::string s_appPath; // .../GeneralsXZH.app

std::string parentOf(const std::string &path)
{
	const size_t slash = path.find_last_of('/');
	return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}
#else
std::string s_flatpakId;
std::string s_flatpakScope; // --user or --system
#endif
} // namespace

void ForkUpdaterPlatform::captureLaunch(int argc, char **argv)
{
	s_args.assign(argv + (argc > 0 ? 1 : 0), argv + argc);
#if defined(__APPLE__)
	char raw[PATH_MAX];
	uint32_t size = sizeof(raw);
	char resolved[PATH_MAX];
	if (_NSGetExecutablePath(raw, &size) == 0 && realpath(raw, resolved))
	{
		// The binary sits in GeneralsXZH.app/Contents/Resources/bin.
		std::string path = resolved;
		for (size_t end = path.size(); end != std::string::npos && end > 0; end = path.find_last_of('/', end - 1))
		{
			const std::string part = path.substr(0, end);
			if (part.size() > 4 && part.compare(part.size() - 4, 4, ".app") == 0)
			{
				s_appPath = part;
				break;
			}
		}
	}
#else
	const char *id = getenv("FLATPAK_ID");
	FILE *info = fopen("/.flatpak-info", "r");
	if (id && info)
	{
		s_flatpakId = id;
		s_flatpakScope = "--system";
		char line[1024];
		while (fgets(line, sizeof(line), info))
		{
			if (strncmp(line, "app-path=", 9) == 0 && strstr(line, "/.local/share/flatpak/"))
				s_flatpakScope = "--user";
		}
	}
	if (info)
		fclose(info);
#endif
}

const char *ForkUpdaterPlatform::assetName()
{
#if defined(__APPLE__) && (defined(__aarch64__) || defined(__arm64__))
	return s_appPath.empty() ? nullptr : "macos-arm64-GeneralsXZH.zip";
#elif !defined(__APPLE__) && defined(__x86_64__)
	return s_flatpakId.empty() ? nullptr : "linux-x86_64-GeneralsXZH.flatpak";
#else
	return nullptr;
#endif
}

bool ForkUpdaterPlatform::stagingDir(std::string *dir, bool create)
{
#if defined(__APPLE__)
	if (s_appPath.empty())
		return false;
	// Beside the .app, so the swap is a rename on one volume. An app run from a
	// translocated or read-only location fails here and falls back to the page.
	const std::string name = s_appPath.substr(s_appPath.find_last_of('/') + 1);
	const std::string path = parentOf(s_appPath) + "/.gxupdate-" + name.substr(0, name.size() - 4);
	if (create && access(parentOf(s_appPath).c_str(), W_OK) != 0)
		return false;
#else
	if (s_flatpakId.empty())
		return false;
	// Flatpak points XDG_CACHE_HOME at ~/.var/app/<id>/cache, a path the host sees too.
	const char *cache = getenv("XDG_CACHE_HOME");
	const char *home = getenv("HOME");
	const std::string base = cache ? std::string(cache) : std::string(home ? home : ".") + "/.cache";
	const std::string path = base + "/gxupdate";
#endif
	if (create)
	{
		mkdir(path.c_str(), 0755);
		if (access(path.c_str(), W_OK) != 0)
			return false;
	}
	else if (!isFile(path))
		return false;
	*dir = path;
	return true;
}

bool ForkUpdaterPlatform::canInstall()
{
#if defined(__APPLE__)
	return true;
#else
	// Fails unless the Flatpak may talk to org.freedesktop.Flatpak.
	return run({ "/usr/bin/flatpak-spawn", "--host", "true" }) == 0;
#endif
}

bool ForkUpdaterPlatform::unpack(const std::string &download, const std::string &dir)
{
#if defined(__APPLE__)
	const std::string target = dir + "/new";
	removeTree(target);
	mkdir(target.c_str(), 0755);
	if (run({ "/usr/bin/ditto", "-x", "-k", download, target }) == 0 && isFile(target + "/GeneralsXZH.app/Contents/MacOS/run.sh"))
		return true;
	removeTree(target);
	return false;
#else
	return rename(download.c_str(), (dir + "/update.flatpak").c_str()) == 0;
#endif
}

bool ForkUpdaterPlatform::install(const std::string &dir)
{
	bool ok = false;
#if defined(__APPLE__)
	const std::string staged = dir + "/new/GeneralsXZH.app";
	const std::string old = dir + "/old.app";
	removeTree(old);
	if (isFile(staged) && rename(s_appPath.c_str(), old.c_str()) == 0)
	{
		ok = rename(staged.c_str(), s_appPath.c_str()) == 0;
		if (!ok)
			rename(old.c_str(), s_appPath.c_str());
	}
#else
	const std::string bundle = dir + "/update.flatpak";
	ok = isFile(bundle)
		&& run({ "/usr/bin/flatpak-spawn", "--host", "flatpak", "install", s_flatpakScope, "--noninteractive", "--reinstall", "-y", bundle }) == 0;
#endif
	removeTree(dir);
	say(ok ? "installed" : "install failed, kept the old build");
	return ok;
}

void ForkUpdaterPlatform::discard(const std::string &dir)
{
	removeTree(dir);
}

int ForkUpdaterPlatform::relaunch(int fallback)
{
	std::vector<std::string> command;
#if defined(__APPLE__)
	// run.sh sets up the libraries and copies generalsx.big into the game data.
	command.push_back(s_appPath + "/Contents/MacOS/run.sh");
#else
	command = { "/usr/bin/flatpak-spawn", "--host", "flatpak", "run", s_flatpakId };
#endif
	command.insert(command.end(), s_args.begin(), s_args.end());
	fflush(nullptr);
	replaceProcess(command);
	return fallback;
}

void ForkUpdaterPlatform::cleanupLeftovers()
{
}

FILE *ForkUpdaterPlatform::openFile(const std::string &path, const char *mode)
{
	return fopen(path.c_str(), mode);
}

bool ForkUpdaterPlatform::removeFile(const std::string &path)
{
	return remove(path.c_str()) == 0;
}

#endif

#endif // SAGE_UPDATE_CHECK
