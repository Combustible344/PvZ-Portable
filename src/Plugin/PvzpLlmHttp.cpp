#include "Plugin/PvzpLlmHttp.h"

#include "PvzpCaBundle.h"

#include <curl/curl.h>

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
