#pragma once

#include <string>
#include <vector>

namespace PvzpLlmHttp
{
	bool Start(const std::string& theUrl, const std::string& theApiKey, const std::string& theBody, std::string& theError);
	bool Busy();
	bool TakeResult(bool& theOk, int& theStatus, std::string& theBody, std::string& theError);
	void Shutdown();
}

namespace PvzpLuaHttp
{
	bool Start(const std::string& theMethod, const std::string& theUrl, const std::string& theBody,
		const std::vector<std::string>& theHeaders, std::string& theError);
	bool Busy();
	bool TakeResult(bool& theOk, int& theStatus, std::string& theBody, std::string& theError,
		std::string& theContentType);
	void Shutdown();
}
