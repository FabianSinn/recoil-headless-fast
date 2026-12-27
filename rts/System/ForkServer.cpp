/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "System/ForkServer.h"

#if defined(HEADLESS_FAST) && !defined(_WIN32)

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

#include "ExternalAI/SkirmishAIData.h"
#include "ExternalAI/SkirmishAIHandler.h"
#include "System/Log/ILog.h"
#include "System/Threading/ThreadPool.h"

namespace ForkServer {

namespace {
	std::string g_controlDir;
	bool g_isForkedChild = false;
	uint32_t g_pendingSeed = 0;

	bool WriteAll(int fd, const char* buf, size_t n) {
		size_t sent = 0;
		while (sent < n) {
			ssize_t r = ::write(fd, buf + sent, n - sent);
			if (r < 0) {
				if (errno == EINTR) continue;
				return false;
			}
			if (r == 0) return false;
			sent += static_cast<size_t>(r);
		}
		return true;
	}

	bool WriteLine(int fd, const std::string& line) {
		std::string s = line + "\n";
		return WriteAll(fd, s.data(), s.size());
	}

	bool ReadLine(int fd, std::string& out) {
		out.clear();
		char ch = 0;
		while (true) {
			ssize_t r = ::read(fd, &ch, 1);
			if (r < 0) {
				if (errno == EINTR) continue;
				return false;
			}
			if (r == 0) {
				return !out.empty();
			}
			if (ch == '\n') {
				if (!out.empty() && out.back() == '\r') out.pop_back();
				return true;
			}
			out.push_back(ch);
			if (out.size() > 65536) return false;
		}
	}

	std::vector<std::string> SplitTab(const std::string& s) {
		std::vector<std::string> parts;
		size_t start = 0;
		while (start <= s.size()) {
			size_t pos = s.find('\t', start);
			if (pos == std::string::npos) {
				parts.push_back(s.substr(start));
				break;
			}
			parts.push_back(s.substr(start, pos - start));
			start = pos + 1;
		}
		return parts;
	}

	void SetAIOption(SkirmishAIData* d, const std::string& key, const std::string& val) {
		if (d->options.find(key) == d->options.end()) {
			d->optionKeys.push_back(key);
		}
		d->options[key] = val;
	}
}

void SetControlDir(const std::string& dir) {
	g_controlDir = dir;
}

bool IsEnabled() {
	return !g_controlDir.empty();
}

bool IsForkedChild() {
	return g_isForkedChild;
}

uint32_t GetPendingSeed() {
	return g_pendingSeed;
}

void ConsumePendingSeed() {
	g_pendingSeed = 0;
}

void ServeBeforeLoadSkirmishAIs() {
	if (!IsEnabled())
		return;

	std::signal(SIGPIPE, SIG_IGN);
	// Shut down all ThreadPool workers so the process is strictly single-threaded before fork().
	ThreadPool::SetThreadCount(0);
	const std::string reqPath = g_controlDir + "/req.fifo";
	const std::string respPath = g_controlDir + "/resp.fifo";

	// Open req.fifo O_RDWR so EOF from a transient client never closes the server loop.
	int reqFd = ::open(reqPath.c_str(), O_RDWR);
	if (reqFd < 0) {
		LOG_L(L_ERROR, "[ForkServer] failed to open %s: %s", reqPath.c_str(), std::strerror(errno));
		::_exit(2);
	}
	int respFd = ::open(respPath.c_str(), O_RDWR);
	if (respFd < 0) {
		LOG_L(L_ERROR, "[ForkServer] failed to open %s: %s", respPath.c_str(), std::strerror(errno));
		::close(reqFd);
		::_exit(2);
	}

	if (!WriteLine(respFd, "READY")) {
		LOG_L(L_ERROR, "[ForkServer] failed to write READY");
		::close(reqFd);
		::close(respFd);
		::_exit(2);
	}

	std::string line;
	while (ReadLine(reqFd, line)) {
		if (line.empty())
			continue;

		if (line == "QUIT") {
			WriteLine(respFd, "BYE");
			break;
		}

		// Reap finished children without blocking.
		while (::waitpid(-1, nullptr, WNOHANG) > 0) {}

		const auto parts = SplitTab(line);
		if (parts.size() < 3 || parts[0] != "FORK") {
			WriteLine(respFd, "ERR BAD_CMD");
			continue;
		}

		const uint32_t seed = static_cast<uint32_t>(std::strtoul(parts[1].c_str(), nullptr, 10));
		const std::string& targetAI = parts[2];

		::fflush(nullptr);
		pid_t pid = ::fork();
		if (pid > 0) {
			WriteLine(respFd, "OK " + std::to_string(pid));
			continue;
		}
		if (pid < 0) {
			WriteLine(respFd, "ERR " + std::to_string(errno));
			continue;
		}

		// Child process: detach from fork-server control FIFOs and patch AI options.
		::close(reqFd);
		::close(respFd);
		g_isForkedChild = true;
		g_pendingSeed = seed;

		std::string oppShortName;
		std::string oppVersion;
		std::vector<std::pair<std::string, std::string>> kvOpts;
		kvOpts.reserve(parts.size() - 3);
		for (size_t i = 3; i < parts.size(); ++i) {
			size_t eq = parts[i].find('=');
			if (eq == std::string::npos) continue;
			std::string k = parts[i].substr(0, eq);
			std::string v = parts[i].substr(eq + 1);
			if (k == "__OPP_SHORT_NAME") {
				oppShortName = std::move(v);
			} else if (k == "__OPP_VERSION") {
				oppVersion = std::move(v);
			} else {
				kvOpts.emplace_back(std::move(k), std::move(v));
			}
		}

		std::vector<uint8_t> aiIds;
		for (const auto& entry : skirmishAIHandler.GetAllSkirmishAIs()) {
			aiIds.push_back(entry.first);
		}
		for (uint8_t id : aiIds) {
			SkirmishAIData* d = skirmishAIHandler.GetSkirmishAI(id);
			if (d == nullptr) continue;
			if (d->shortName == targetAI) {
				for (const auto& kv : kvOpts) {
					SetAIOption(d, kv.first, kv.second);
				}
			} else {
				if (!oppShortName.empty()) d->shortName = oppShortName;
				if (!oppVersion.empty()) d->version = oppVersion;
			}
		}

		return;
	}

	// Drain any remaining children cleanly before exiting template server.
	while (::waitpid(-1, nullptr, 0) > 0) {}
	::close(reqFd);
	::close(respFd);
	::_exit(0);
}

} // namespace ForkServer

#else

namespace ForkServer {
	void SetControlDir(const std::string&) {}
	bool IsEnabled() { return false; }
	bool IsForkedChild() { return false; }
	uint32_t GetPendingSeed() { return 0; }
	void ConsumePendingSeed() {}
	void ServeBeforeLoadSkirmishAIs() {}
}

#endif
