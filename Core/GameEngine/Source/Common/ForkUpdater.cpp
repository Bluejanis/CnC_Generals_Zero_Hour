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

// FILE: ForkUpdater.cpp //////////////////////////////////////////////////
// GeneralsX @feature ClaudeCode 18/12/2026 Release check, download and
// verification for the fork's self-update. See ForkUpdater.h.

#ifdef SAGE_UPDATE_CHECK

#include "Common/ForkUpdater.h"
#include "ForkUpdaterPlatform.h"

#include "Common/GlobalData.h"
#include "GameNetwork/NetworkInterface.h"

#include "gitinfo.h"

#include <SDL3/SDL.h>
#include <curl/curl.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace
{
const char *const kApiUrl = "https://api.github.com/repos/Bluejanis/GeneralsX/releases/latest";
const char *const kReleasesPage = "https://github.com/Bluejanis/GeneralsX/releases/latest";

SDL_AtomicInt s_state = { ForkUpdater::STATE_IDLE };
SDL_AtomicInt s_progress = { 0 };
SDL_AtomicInt s_restart = { 0 };
SDL_AtomicInt s_finished = { 1 };
bool s_started = false;
char s_tag[128] = { 0 };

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

void setState(ForkUpdater::State state)
{
	SDL_SetAtomicInt(&s_state, state);
}

bool selfTest()
{
	return SDL_getenv("GENERALSX_UPDATE_SELFTEST") != nullptr;
}

// The release this build is; nullptr for development builds, which never update themselves.
const char *localTag()
{
	if (const char *pretend = SDL_getenv("GENERALSX_UPDATE_LOCAL_TAG"))
		return pretend;
	if (GitReleaseDate[0] == '\0' || GitUncommittedChanges)
		return nullptr;
	return GitReleaseName;
}

// Lockstep matches suffer from a saturated line: download slowly while one runs.
bool inNetworkGame()
{
	return TheNetwork != nullptr;
}

// ---------------------------------------------------------------------------
// SHA-256 (FIPS 180-4), so the download is checked against GitHub's digest.
// ---------------------------------------------------------------------------
struct Sha256
{
	uint32_t h[8];
	uint8_t block[64];
	uint64_t length;
	size_t used;

	Sha256()
	{
		static const uint32_t init[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
		memcpy(h, init, sizeof(h));
		length = 0;
		used = 0;
	}

	static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

	void compress(const uint8_t *p)
	{
		static const uint32_t k[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
			0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
			0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
			0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
			0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
			0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
		uint32_t w[64];
		for (int i = 0; i < 16; ++i)
			w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
		for (int i = 16; i < 64; ++i)
		{
			const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
			const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
		for (int i = 0; i < 64; ++i)
		{
			const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
			const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
			hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
		}
		h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
	}

	void update(const void *data, size_t size)
	{
		const uint8_t *p = static_cast<const uint8_t *>(data);
		length += size;
		while (size > 0)
		{
			const size_t take = (64 - used < size) ? 64 - used : size;
			memcpy(block + used, p, take);
			used += take;
			p += take;
			size -= take;
			if (used == 64)
			{
				compress(block);
				used = 0;
			}
		}
	}

	std::string hex()
	{
		const uint64_t bits = length * 8;
		const uint8_t pad = 0x80;
		update(&pad, 1);
		const uint8_t zero = 0;
		while (used != 56)
			update(&zero, 1);
		uint8_t tail[8];
		for (int i = 0; i < 8; ++i)
			tail[i] = (uint8_t)(bits >> (56 - i * 8));
		update(tail, 8);
		static const char digits[] = "0123456789abcdef";
		std::string out;
		for (int i = 0; i < 8; ++i)
			for (int shift = 28; shift >= 0; shift -= 4)
				out.push_back(digits[(h[i] >> shift) & 0xf]);
		return out;
	}
};

// ---------------------------------------------------------------------------
// HTTP
// ---------------------------------------------------------------------------
void setupCurl(CURL *curl, const char *url)
{
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "GeneralsX-fork-updater");
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#ifdef _WIN32
	// The Windows build's libcurl uses OpenSSL, which knows no CA store of its own.
	curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
#endif
}

size_t appendBody(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	std::string *body = static_cast<std::string *>(userdata);
	const size_t total = size * nmemb;
	if (body->size() + total > 4 * 1024 * 1024)
		return 0;
	body->append(ptr, total);
	return total;
}

bool httpGet(const char *url, std::string *body)
{
	CURL *curl = curl_easy_init();
	if (!curl)
		return false;
	setupCurl(curl, url);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendBody);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
	struct curl_slist *headers = nullptr;
	headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
	headers = curl_slist_append(headers, "X-GitHub-Api-Version: 2022-11-28");
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	const CURLcode res = curl_easy_perform(curl);
	long status = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	if (res != CURLE_OK || status != 200)
	{
		say("release check failed: curl %d, HTTP %ld", (int)res, status);
		return false;
	}
	return true;
}

struct Download
{
	FILE *file;
	Sha256 sha;
};

size_t writeDownload(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	Download *download = static_cast<Download *>(userdata);
	const size_t total = size * nmemb;
	if (fwrite(ptr, 1, total, download->file) != total)
		return 0;
	download->sha.update(ptr, total);
	if (inNetworkGame())
		SDL_Delay(30); // at most a few hundred KB/s while a match runs
	return total;
}

int downloadProgress(void *, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
	if (total > 0)
		SDL_SetAtomicInt(&s_progress, (int)(now * 100 / total));
	return 0;
}

bool downloadFile(const char *url, const std::string &path, std::string *sha256Hex)
{
	Download download;
	download.file = ForkUpdaterPlatform::openFile(path, "wb");
	if (!download.file)
	{
		say("cannot write %s", path.c_str());
		return false;
	}
	CURL *curl = curl_easy_init();
	if (!curl)
	{
		fclose(download.file);
		return false;
	}
	setupCurl(curl, url);
	// No total timeout for a large file on a slow line; give up when it stalls.
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeDownload);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &download);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, downloadProgress);
	const CURLcode res = curl_easy_perform(curl);
	long status = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
	curl_easy_cleanup(curl);
	const bool closed = fclose(download.file) == 0;
	if (res != CURLE_OK || status != 200 || !closed)
	{
		say("download failed: curl %d, HTTP %ld", (int)res, status);
		return false;
	}
	*sha256Hex = download.sha.hex();
	return true;
}

std::string readSmallFile(const std::string &path)
{
	std::string text;
	if (FILE *file = ForkUpdaterPlatform::openFile(path, "rb"))
	{
		char buffer[256];
		const size_t got = fread(buffer, 1, sizeof(buffer), file);
		text.assign(buffer, got);
		fclose(file);
	}
	while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
		text.pop_back();
	return text;
}

bool writeSmallFile(const std::string &path, const std::string &text)
{
	FILE *file = ForkUpdaterPlatform::openFile(path, "wb");
	if (!file)
		return false;
	const bool written = fwrite(text.data(), 1, text.size(), file) == text.size();
	return fclose(file) == 0 && written;
}

// ---------------------------------------------------------------------------
// Background work: check, download, verify, unpack.
// ---------------------------------------------------------------------------
void runCheck()
{
	const char *local = localTag();
	setState(ForkUpdater::STATE_CHECKING);

	std::string body;
	std::string remote;
	if (!httpGet(kApiUrl, &body) || !ForkUpdater::extractString(body, "tag_name", &remote))
	{
		setState(ForkUpdater::STATE_FAILED);
		return;
	}
	if (!ForkUpdater::isNewerRelease(remote.c_str(), local))
	{
		say("%s is current (latest release %s)", local, remote.c_str());
		setState(ForkUpdater::STATE_UP_TO_DATE);
		return;
	}
	strncpy(s_tag, remote.c_str(), sizeof(s_tag) - 1);
	say("newer release %s (this is %s)", s_tag, local);

	const char *asset = ForkUpdaterPlatform::assetName();
	std::string dir;
	std::string url;
	std::string expected;
	if (!asset || !ForkUpdaterPlatform::stagingDir(&dir, true) || !ForkUpdaterPlatform::canInstall()
		|| !ForkUpdater::findAsset(body, asset, &url, &expected))
	{
		say("this install cannot update itself, pointing to the release page");
		setState(ForkUpdater::STATE_MANUAL);
		return;
	}

	const std::string marker = dir + "/tag.txt";
	if (readSmallFile(marker) == remote)
	{
		setState(ForkUpdater::STATE_READY);
		return;
	}
	ForkUpdaterPlatform::removeFile(marker);

	setState(ForkUpdater::STATE_DOWNLOADING);
	const std::string part = dir + "/download.part";
	std::string actual;
	if (!downloadFile(url.c_str(), part, &actual))
	{
		ForkUpdaterPlatform::removeFile(part);
		setState(ForkUpdater::STATE_FAILED);
		return;
	}
	if (actual != expected)
	{
		say("checksum mismatch: got %s, release says %s", actual.c_str(), expected.c_str());
		ForkUpdaterPlatform::removeFile(part);
		setState(ForkUpdater::STATE_FAILED);
		return;
	}

	// Unpacking takes the disk and a core for a few seconds: not during a match.
	while (inNetworkGame())
		SDL_Delay(1000);

	if (!ForkUpdaterPlatform::unpack(part, dir))
	{
		say("unpacking %s failed", asset);
		ForkUpdaterPlatform::removeFile(part);
		setState(ForkUpdater::STATE_FAILED);
		return;
	}
	ForkUpdaterPlatform::removeFile(part);
	if (!writeSmallFile(marker, remote))
	{
		setState(ForkUpdater::STATE_FAILED);
		return;
	}
	say("%s is ready and installs when the game quits", s_tag);
	setState(ForkUpdater::STATE_READY);
}

int SDLCALL workerThread(void *)
{
	SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
	runCheck();
	SDL_SetAtomicInt(&s_finished, 1);
	return 0;
}

bool parseRelease(const char *tag, int out[6])
{
	int used = 0;
	if (!tag || sscanf(tag, "%d.%d.%d-bluejanis-%d-%d-%d%n", &out[0], &out[1], &out[2], &out[3], &out[4], &out[5], &used) != 6)
		return false;
	// "-preview", "-rc" and the like are never offered.
	return tag[used] == '\0';
}
} // namespace

// ---------------------------------------------------------------------------
// Public interface
// ---------------------------------------------------------------------------
bool ForkUpdater::isNewerRelease(const char *remoteTag, const char *localTag)
{
	int remote[6];
	int local[6];
	if (!parseRelease(remoteTag, remote) || !parseRelease(localTag, local))
		return false;
	for (int i = 0; i < 6; ++i)
	{
		if (remote[i] != local[i])
			return remote[i] > local[i];
	}
	return false;
}

bool ForkUpdater::extractString(const std::string &json, const char *key, std::string *value, size_t from, size_t *foundAt)
{
	const std::string quoted = std::string("\"") + key + "\"";
	for (size_t pos = json.find(quoted, from); pos != std::string::npos; pos = json.find(quoted, pos + 1))
	{
		size_t p = pos + quoted.size();
		while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\n' || json[p] == '\r'))
			++p;
		if (p >= json.size() || json[p] != ':')
			continue;
		++p;
		while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\n' || json[p] == '\r'))
			++p;
		if (p >= json.size() || json[p] != '"')
			continue; // null or a number
		value->clear();
		for (++p; p < json.size() && json[p] != '"'; ++p)
		{
			if (json[p] == '\\' && p + 1 < json.size())
				++p;
			value->push_back(json[p]);
		}
		if (foundAt)
			*foundAt = pos;
		return true;
	}
	return false;
}

bool ForkUpdater::findAsset(const std::string &json, const char *assetName, std::string *url, std::string *sha256Hex)
{
	std::string name;
	size_t at = 0;
	for (size_t from = 0; extractString(json, "name", &name, from, &at); from = at + 1)
	{
		if (name != assetName)
			continue;
		// browser_download_url closes an asset object; its digest comes before it.
		size_t urlAt = 0;
		size_t digestAt = 0;
		std::string digest;
		if (!extractString(json, "browser_download_url", url, at, &urlAt))
			return false;
		if (!extractString(json, "digest", &digest, at, &digestAt) || digestAt > urlAt)
			return false;
		if (digest.compare(0, 7, "sha256:") != 0 || digest.size() != 7 + 64)
			return false;
		*sha256Hex = digest.substr(7);
		return true;
	}
	return false;
}

void ForkUpdater::start()
{
	if (s_started)
		return;
	s_started = true;

	const char *local = localTag();
	if (!local)
	{
		say("development build, no self-update");
		return;
	}
	if (TheGlobalData && !TheGlobalData->m_checkForUpdates)
	{
		say("update checks are switched off");
		return;
	}

	curl_global_init(CURL_GLOBAL_DEFAULT);
	SDL_SetAtomicInt(&s_finished, 0);
	SDL_Thread *thread = SDL_CreateThread(workerThread, "ForkUpdater", nullptr);
	if (!thread)
	{
		SDL_SetAtomicInt(&s_finished, 1);
		return;
	}
	SDL_DetachThread(thread);
}

ForkUpdater::State ForkUpdater::state()
{
	return (State)SDL_GetAtomicInt(&s_state);
}

const char *ForkUpdater::latestTag()
{
	return s_tag;
}

int ForkUpdater::progressPercent()
{
	return SDL_GetAtomicInt(&s_progress);
}

void ForkUpdater::requestRestart()
{
	SDL_SetAtomicInt(&s_restart, 1);
}

const char *ForkUpdater::releasesPage()
{
	return kReleasesPage;
}

bool ForkUpdater::installAtStartup(int argc, char **argv, int *exitCode)
{
	ForkUpdaterPlatform::captureLaunch(argc, argv);
	ForkUpdaterPlatform::cleanupLeftovers();

	const char *selfTestMode = SDL_getenv("GENERALSX_UPDATE_SELFTEST");
	if (selfTestMode)
	{
		// Downloads during this run and installs at its end, as a real session would.
		say("self-test (%s)", selfTestMode);
		if (strcmp(selfTestMode, "restart") == 0)
			requestRestart();
		start();
		return false;
	}

	std::string dir;
	if (!ForkUpdaterPlatform::stagingDir(&dir, false))
		return false;
	const std::string staged = readSmallFile(dir + "/tag.txt");
	if (staged.empty())
		return false;
	if (!isNewerRelease(staged.c_str(), localTag()))
	{
		// Someone installed this or a newer release by hand meanwhile.
		ForkUpdaterPlatform::discard(dir);
		return false;
	}
	say("installing %s staged by the last session", staged.c_str());
	if (!ForkUpdaterPlatform::install(dir))
		return false;
	*exitCode = ForkUpdaterPlatform::relaunch(0);
	return true;
}

int ForkUpdater::finishAtExit(int exitCode)
{
	if (selfTest())
	{
		while (SDL_GetAtomicInt(&s_finished) == 0)
			SDL_Delay(200);
	}
	if (state() != STATE_READY)
		return exitCode;
	std::string dir;
	if (!ForkUpdaterPlatform::stagingDir(&dir, false))
		return exitCode;
	say("installing %s", s_tag);
	if (!ForkUpdaterPlatform::install(dir))
		return exitCode;
	if (SDL_GetAtomicInt(&s_restart) == 0)
		return exitCode;
	return ForkUpdaterPlatform::relaunch(exitCode);
}

#endif // SAGE_UPDATE_CHECK
