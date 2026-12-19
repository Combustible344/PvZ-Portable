#pragma once

#include <string>

namespace PvzpLlmHttp
{
	bool Start(const std::string& theUrl, const std::string& theApiKey, const std::string& theBody, std::string& theError);
	bool Busy();
	bool TakeResult(bool& theOk, int& theStatus, std::string& theBody, std::string& theError);
	void Shutdown();
}
