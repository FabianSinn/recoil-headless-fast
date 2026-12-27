/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#ifndef SPRING_FORK_SERVER_H
#define SPRING_FORK_SERVER_H

#include <cstdint>
#include <string>

namespace ForkServer {
	void SetControlDir(const std::string& dir);
	bool IsEnabled();
	bool IsForkedChild();
	uint32_t GetPendingSeed();
	void ConsumePendingSeed();
	void ServeBeforeLoadSkirmishAIs();
}

#endif // SPRING_FORK_SERVER_H
