#include "Plugin/PvzpLlmHttp.h"

#include "PvzpCaBundle.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace
{
	std::mutex gMutex;
	std::thread gThread;
	bool gBusy = false;
	bool gHasResult = false;
	bool gResultOk = false;
	int gResultStatus = 0;
	std::string gResultBody;
	std::string gResultError;
	std::once_flag gCurlInitOnce;
	bool gCurlInitOk = false;

	void SetResult(bool theOk, int theStatus, std::string theBody, std::string theError)
	{
		std::lock_guard aLock(gMutex);
		gBusy = false;
		gHasResult = true;
		gResultOk = theOk;
		gResultStatus = theStatus;
		gResultBody = std::move(theBody);
		gResultError = std::move(theError);
	}

	size_t WriteBody(char* theData, size_t theSize, size_t theCount, void* theUserData)
	{
		if (theSize != 0 && theCount > SIZE_MAX / theSize)
			return 0;
		const size_t aBytes = theSize * theCount;
		static_cast<std::string*>(theUserData)->append(theData, aBytes);
		return aBytes;
	}

	void RunRequest(std::string theUrl, std::string theApiKey, std::string theBody)
	{
		std::string aResponse;
		std::string anError;
		int aStatus = 0;
		bool aOk = false;

		std::call_once(gCurlInitOnce, [] { gCurlInitOk = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK; });
		CURL* aCurl = gCurlInitOk ? curl_easy_init() : nullptr;
		if (aCurl == nullptr)
		{
			SetResult(false, 0, {}, "libcurl initialization failed");
			return;
		}

		curl_slist* aHeaders = nullptr;
		aHeaders = curl_slist_append(aHeaders, "Content-Type: application/json");
		aHeaders = curl_slist_append(aHeaders, "Accept: application/json");
		const std::string anAuth = "Authorization: Bearer " + theApiKey;
		aHeaders = curl_slist_append(aHeaders, anAuth.c_str());

		curl_blob aCaBundle{};
		aCaBundle.data = const_cast<char*>(kPvzpCaBundlePem);
		aCaBundle.len = std::strlen(kPvzpCaBundlePem);
		aCaBundle.flags = 0;

		curl_easy_setopt(aCurl, CURLOPT_URL, theUrl.c_str());
		curl_easy_setopt(aCurl, CURLOPT_POST, 1L);
		curl_easy_setopt(aCurl, CURLOPT_HTTPHEADER, aHeaders);
		curl_easy_setopt(aCurl, CURLOPT_POSTFIELDS, theBody.data());
		curl_easy_setopt(aCurl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(theBody.size()));
		curl_easy_setopt(aCurl, CURLOPT_WRITEFUNCTION, WriteBody);
		curl_easy_setopt(aCurl, CURLOPT_WRITEDATA, &aResponse);
		curl_easy_setopt(aCurl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(aCurl, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
		curl_easy_setopt(aCurl, CURLOPT_TIMEOUT_MS, 25000L);
		curl_easy_setopt(aCurl, CURLOPT_FOLLOWLOCATION, 0L);
		curl_easy_setopt(aCurl, CURLOPT_USERAGENT, "PvZ-Portable Lua LLM/1.0");
		curl_easy_setopt(aCurl, CURLOPT_SSL_VERIFYPEER, 1L);
		curl_easy_setopt(aCurl, CURLOPT_SSL_VERIFYHOST, 2L);
		curl_easy_setopt(aCurl, CURLOPT_CAINFO_BLOB, &aCaBundle);

		const CURLcode aCode = curl_easy_perform(aCurl);
		if (aCode == CURLE_OK)
		{
			curl_easy_getinfo(aCurl, CURLINFO_RESPONSE_CODE, &aStatus);
			aOk = aStatus >= 200 && aStatus < 300;
		}
		else
		{
			anError = curl_easy_strerror(aCode);
		}
		curl_slist_free_all(aHeaders);
		curl_easy_cleanup(aCurl);
		SetResult(aOk, aStatus, std::move(aResponse), std::move(anError));
	}
}

namespace PvzpLlmHttp
{
	bool Start(const std::string& theUrl, const std::string& theApiKey, const std::string& theBody, std::string& theError)
	{
		std::lock_guard aLock(gMutex);
		if (gBusy)
		{
			theError = "request already in progress";
			return false;
		}
		if (gThread.joinable())
			gThread.join();
		gHasResult = false;
		gResultBody.clear();
		gResultError.clear();
		gResultStatus = 0;
		gBusy = true;
		gThread = std::thread(RunRequest, theUrl, theApiKey, theBody);
		return true;
	}

	bool Busy()
	{
		std::lock_guard aLock(gMutex);
		return gBusy;
	}

	bool TakeResult(bool& theOk, int& theStatus, std::string& theBody, std::string& theError)
	{
		std::lock_guard aLock(gMutex);
		if (!gHasResult)
			return false;
		theOk = gResultOk;
		theStatus = gResultStatus;
		theBody = gResultBody;
		theError = gResultError;
		gHasResult = false;
		return true;
	}

	void Shutdown()
	{
		std::thread aThread;
		{
			std::lock_guard aLock(gMutex);
			aThread = std::move(gThread);
		}
		if (aThread.joinable())
			aThread.join();
		std::lock_guard aLock(gMutex);
		gBusy = false;
		gHasResult = false;
		gResultBody.clear();
		gResultError.clear();
	}
}

namespace
{
	constexpr size_t kLuaHttpMaxResponseBytes = 4 * 1024 * 1024;

	std::mutex gLuaHttpMutex;
	std::thread gLuaHttpThread;
	bool gLuaHttpBusy = false;
	bool gLuaHttpHasResult = false;
	bool gLuaHttpResultOk = false;
	int gLuaHttpResultStatus = 0;
	std::string gLuaHttpResultBody;
	std::string gLuaHttpResultError;
	std::string gLuaHttpResultContentType;

	struct LuaHttpResponse
	{
		std::string mBody;
		bool mTooLarge = false;
	};

	void SetLuaHttpResult(bool theOk, int theStatus, std::string theBody, std::string theError,
		std::string theContentType)
	{
		std::lock_guard aLock(gLuaHttpMutex);
		gLuaHttpBusy = false;
		gLuaHttpHasResult = true;
		gLuaHttpResultOk = theOk;
		gLuaHttpResultStatus = theStatus;
		gLuaHttpResultBody = std::move(theBody);
		gLuaHttpResultError = std::move(theError);
		gLuaHttpResultContentType = std::move(theContentType);
	}

	size_t WriteLuaHttpBody(char* theData, size_t theSize, size_t theCount, void* theUserData)
	{
		LuaHttpResponse* aResponse = static_cast<LuaHttpResponse*>(theUserData);
		if (theSize == 0 || theCount == 0)
			return 0;
		const size_t aRemaining = kLuaHttpMaxResponseBytes - std::min(kLuaHttpMaxResponseBytes, aResponse->mBody.size());
		if (theCount > aRemaining / theSize)
		{
			aResponse->mTooLarge = true;
			return 0;
		}
		aResponse->mBody.append(theData, theSize * theCount);
		return theSize * theCount;
	}

	std::string LowerAscii(std::string theText)
	{
		std::transform(theText.begin(), theText.end(), theText.begin(),
			[](unsigned char aChar) { return static_cast<char>(std::tolower(aChar)); });
		return theText;
	}

	bool HasPrefixIgnoreCase(const std::string& theText, const char* thePrefix)
	{
		const size_t aPrefixLength = std::strlen(thePrefix);
		if (theText.size() < aPrefixLength)
			return false;
		for (size_t aIndex = 0; aIndex < aPrefixLength; ++aIndex)
		{
			if (std::tolower(static_cast<unsigned char>(theText[aIndex]))
				!= std::tolower(static_cast<unsigned char>(thePrefix[aIndex])))
				return false;
		}
		return true;
	}

	void RunLuaHttpRequest(std::string theMethod, std::string theUrl, std::string theBody,
		std::vector<std::string> theHeaders)
	{
		LuaHttpResponse aResponse;
		std::string anError;
		std::string aContentType;
		int aStatus = 0;
		bool aOk = false;

		std::call_once(gCurlInitOnce, [] { gCurlInitOk = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK; });
		CURL* aCurl = gCurlInitOk ? curl_easy_init() : nullptr;
		if (aCurl == nullptr)
		{
			SetLuaHttpResult(false, 0, {}, "libcurl initialization failed", {});
			return;
		}

		curl_slist* aHeaderList = nullptr;
		for (const std::string& aHeader : theHeaders)
			aHeaderList = curl_slist_append(aHeaderList, aHeader.c_str());

		curl_blob aCaBundle{};
		aCaBundle.data = const_cast<char*>(kPvzpCaBundlePem);
		aCaBundle.len = std::strlen(kPvzpCaBundlePem);
		aCaBundle.flags = 0;

		curl_easy_setopt(aCurl, CURLOPT_URL, theUrl.c_str());
		curl_easy_setopt(aCurl, CURLOPT_CUSTOMREQUEST, theMethod.c_str());
		if (theMethod == "HEAD")
		{
			curl_easy_setopt(aCurl, CURLOPT_NOBODY, 1L);
		}
		else if (!theBody.empty() || theMethod == "POST" || theMethod == "PUT"
			|| theMethod == "PATCH")
		{
			curl_easy_setopt(aCurl, CURLOPT_POSTFIELDS, theBody.data());
			curl_easy_setopt(aCurl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(theBody.size()));
		}
		curl_easy_setopt(aCurl, CURLOPT_HTTPHEADER, aHeaderList);
		curl_easy_setopt(aCurl, CURLOPT_WRITEFUNCTION, WriteLuaHttpBody);
		curl_easy_setopt(aCurl, CURLOPT_WRITEDATA, &aResponse);
		curl_easy_setopt(aCurl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(aCurl, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
		curl_easy_setopt(aCurl, CURLOPT_TIMEOUT_MS, 20000L);
		curl_easy_setopt(aCurl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(aCurl, CURLOPT_MAXREDIRS, 5L);
		curl_easy_setopt(aCurl, CURLOPT_PROTOCOLS_STR, "http,https");
		curl_easy_setopt(aCurl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
		curl_easy_setopt(aCurl, CURLOPT_USERAGENT, "PvZ-Portable Lua HTTP/1.0");
		curl_easy_setopt(aCurl, CURLOPT_SSL_VERIFYPEER, 1L);
		curl_easy_setopt(aCurl, CURLOPT_SSL_VERIFYHOST, 2L);
		curl_easy_setopt(aCurl, CURLOPT_CAINFO_BLOB, &aCaBundle);

		const CURLcode aCode = curl_easy_perform(aCurl);
		if (aCode == CURLE_OK)
		{
			long aStatusCode = 0;
			curl_easy_getinfo(aCurl, CURLINFO_RESPONSE_CODE, &aStatusCode);
			aStatus = static_cast<int>(aStatusCode);
			char* aType = nullptr;
			if (curl_easy_getinfo(aCurl, CURLINFO_CONTENT_TYPE, &aType) == CURLE_OK && aType != nullptr)
				aContentType = aType;
			aOk = aStatus >= 200 && aStatus < 300;
		}
		else if (aResponse.mTooLarge)
		{
			anError = "response too large";
			aResponse.mBody.clear();
		}
		else
		{
			anError = curl_easy_strerror(aCode);
		}

		curl_slist_free_all(aHeaderList);
		curl_easy_cleanup(aCurl);
		SetLuaHttpResult(aOk, aStatus, std::move(aResponse.mBody), std::move(anError),
			std::move(aContentType));
	}
}

namespace PvzpLuaHttp
{
	bool Start(const std::string& theMethod, const std::string& theUrl, const std::string& theBody,
		const std::vector<std::string>& theHeaders, std::string& theError)
	{
		std::string aMethod = theMethod;
		std::transform(aMethod.begin(), aMethod.end(), aMethod.begin(),
			[](unsigned char aChar) { return static_cast<char>(std::toupper(aChar)); });
		static const char* const aAllowedMethods[] = { "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD" };
		if (std::find(std::begin(aAllowedMethods), std::end(aAllowedMethods), aMethod) == std::end(aAllowedMethods))
		{
			theError = "unsupported HTTP method";
			return false;
		}
		if (!HasPrefixIgnoreCase(theUrl, "https://") && !HasPrefixIgnoreCase(theUrl, "http://"))
		{
			theError = "only http:// and https:// URLs are allowed";
			return false;
		}
		if (theUrl.size() > 8192)
		{
			theError = "URL too long";
			return false;
		}
		if (theBody.size() > 1024 * 1024)
		{
			theError = "request body too large";
			return false;
		}

		std::vector<std::string> aHeaders = theHeaders;
		bool aHasContentType = false;
		for (const std::string& aHeader : aHeaders)
		{
			if (HasPrefixIgnoreCase(aHeader, "content-type:"))
				aHasContentType = true;
		}
		if (!theBody.empty() && !aHasContentType)
			aHeaders.push_back("Content-Type: application/json");

		std::lock_guard aLock(gLuaHttpMutex);
		if (gLuaHttpBusy)
		{
			theError = "HTTP request already in progress";
			return false;
		}
		if (gLuaHttpThread.joinable())
			gLuaHttpThread.join();
		gLuaHttpHasResult = false;
		gLuaHttpResultBody.clear();
		gLuaHttpResultError.clear();
		gLuaHttpResultContentType.clear();
		gLuaHttpResultStatus = 0;
		gLuaHttpBusy = true;
		gLuaHttpThread = std::thread(RunLuaHttpRequest, aMethod, theUrl, theBody, std::move(aHeaders));
		return true;
	}

	bool Busy()
	{
		std::lock_guard aLock(gLuaHttpMutex);
		return gLuaHttpBusy;
	}

	bool TakeResult(bool& theOk, int& theStatus, std::string& theBody, std::string& theError,
		std::string& theContentType)
	{
		std::lock_guard aLock(gLuaHttpMutex);
		if (!gLuaHttpHasResult)
			return false;
		theOk = gLuaHttpResultOk;
		theStatus = gLuaHttpResultStatus;
		theBody = gLuaHttpResultBody;
		theError = gLuaHttpResultError;
		theContentType = gLuaHttpResultContentType;
		gLuaHttpHasResult = false;
		return true;
	}

	void Shutdown()
	{
		std::thread aThread;
		{
			std::lock_guard aLock(gLuaHttpMutex);
			aThread = std::move(gLuaHttpThread);
		}
		if (aThread.joinable())
			aThread.join();
		std::lock_guard aLock(gLuaHttpMutex);
		gLuaHttpBusy = false;
		gLuaHttpHasResult = false;
		gLuaHttpResultBody.clear();
		gLuaHttpResultError.clear();
		gLuaHttpResultContentType.clear();
	}
}
