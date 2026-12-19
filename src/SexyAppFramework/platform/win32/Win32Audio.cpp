/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 *
 * PvZ-Portable is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * PvZ-Portable is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with PvZ-Portable. If not, see <https://www.gnu.org/licenses/>.
 */

#include "platform/audio/AudioOutputDevice.h"
#include "misc/Log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace Sexy;

namespace
{

constexpr int kOutputSampleRate = 44100;
constexpr int kOutputChannels = 2;
constexpr int kOutputFramesPerBuffer = 1024;
constexpr int kOutputBufferCount = 4;

class WaveOutDevice final : public AudioOutputDevice
{
public:
	using RenderCallback = std::function<void(int16_t*, size_t)>;

	~WaveOutDevice() override { Stop(); }

	bool Start(RenderCallback theCallback) override
	{
		if (mHandle != nullptr)
			return true;
		mRender = std::move(theCallback);

		WAVEFORMATEX aFormat{};
		aFormat.wFormatTag = WAVE_FORMAT_PCM;
		aFormat.nChannels = kOutputChannels;
		aFormat.nSamplesPerSec = kOutputSampleRate;
		aFormat.wBitsPerSample = 16;
		aFormat.nBlockAlign = static_cast<WORD>(aFormat.nChannels * aFormat.wBitsPerSample / 8);
		aFormat.nAvgBytesPerSec = aFormat.nSamplesPerSec * aFormat.nBlockAlign;

		for (int i = 0; i < kOutputBufferCount; ++i)
		{
			mDone[i] = CreateEventW(nullptr, FALSE, FALSE, nullptr);
			if (mDone[i] == nullptr)
			{
				CleanupEvents();
				return false;
			}
		}

		const MMRESULT aResult = waveOutOpen(&mHandle, WAVE_MAPPER, &aFormat,
			reinterpret_cast<DWORD_PTR>(&WaveOutDevice::WaveOutProc), reinterpret_cast<DWORD_PTR>(this), CALLBACK_FUNCTION);
		if (aResult != MMSYSERR_NOERROR)
		{
			LogInfoLn("Audio: waveOutOpen failed ({})", static_cast<int>(aResult));
			mHandle = nullptr;
			CleanupEvents();
			return false;
		}

		for (int i = 0; i < kOutputBufferCount; ++i)
		{
			mBuffers[i].assign(static_cast<size_t>(kOutputFramesPerBuffer) * kOutputChannels, 0);
			WAVEHDR& aHeader = mHeaders[i];
			aHeader = {};
			aHeader.lpData = reinterpret_cast<LPSTR>(mBuffers[i].data());
			aHeader.dwBufferLength = static_cast<DWORD>(mBuffers[i].size() * sizeof(int16_t));
			aHeader.dwUser = static_cast<DWORD_PTR>(i);
			waveOutPrepareHeader(mHandle, &aHeader, sizeof(aHeader));
		}

		mRunning = true;
		mPaused = false;
		mWorker = std::thread(&WaveOutDevice::ThreadMain, this);
		return true;
	}

	void Stop() override
	{
		if (mHandle == nullptr)
			return;
		mRunning = false;
		for (int i = 0; i < kOutputBufferCount; ++i)
			if (mDone[i] != nullptr)
				SetEvent(mDone[i]);
		if (mWorker.joinable())
			mWorker.join();

		waveOutReset(mHandle);
		for (int i = 0; i < kOutputBufferCount; ++i)
		{
			if ((mHeaders[i].dwFlags & WHDR_PREPARED) != 0)
				waveOutUnprepareHeader(mHandle, &mHeaders[i], sizeof(WAVEHDR));
		}
		waveOutClose(mHandle);
		mHandle = nullptr;
		for (int i = 0; i < kOutputBufferCount; ++i)
			mBuffers[i].clear();
		CleanupEvents();
	}

	void Pause(bool thePaused) override
	{
		if (mHandle == nullptr || mPaused == thePaused)
			return;
		if (thePaused)
			waveOutPause(mHandle);
		else
			waveOutRestart(mHandle);
		mPaused = thePaused;
	}

	bool IsOpen() const override { return mHandle != nullptr; }

private:
	static void CALLBACK WaveOutProc(HWAVEOUT, UINT theMessage, DWORD_PTR theInstance, DWORD_PTR theParam1, DWORD_PTR)
	{
		if (theMessage != WOM_DONE)
			return;
		auto* aThis = reinterpret_cast<WaveOutDevice*>(theInstance);
		auto* aHeader = reinterpret_cast<WAVEHDR*>(theParam1);
		const int aIndex = static_cast<int>(aHeader->dwUser);
		if (aThis != nullptr && aIndex >= 0 && aIndex < kOutputBufferCount && aThis->mDone[aIndex] != nullptr)
			SetEvent(aThis->mDone[aIndex]);
	}

	void RenderBuffer(int theIndex)
	{
		auto& aBuffer = mBuffers[theIndex];
		std::fill(aBuffer.begin(), aBuffer.end(), 0);
		if (mRender)
			mRender(aBuffer.data(), kOutputFramesPerBuffer);
	}

	void ThreadMain()
	{
		for (int i = 0; i < kOutputBufferCount && mRunning; ++i)
		{
			RenderBuffer(i);
			waveOutWrite(mHandle, &mHeaders[i], sizeof(WAVEHDR));
		}

		while (mRunning)
		{
			const DWORD aWait = WaitForMultipleObjects(kOutputBufferCount, mDone, FALSE, 100);
			if (aWait >= WAIT_OBJECT_0 && aWait < WAIT_OBJECT_0 + kOutputBufferCount)
			{
				const int aIndex = static_cast<int>(aWait - WAIT_OBJECT_0);
				ResetEvent(mDone[aIndex]);
				if (!mRunning)
					break;
				RenderBuffer(aIndex);
				waveOutWrite(mHandle, &mHeaders[aIndex], sizeof(WAVEHDR));
			}
		}
	}

	void CleanupEvents()
	{
		for (int i = 0; i < kOutputBufferCount; ++i)
		{
			if (mDone[i] != nullptr)
			{
				CloseHandle(mDone[i]);
				mDone[i] = nullptr;
			}
		}
	}

	HWAVEOUT mHandle = nullptr;
	HANDLE mDone[kOutputBufferCount]{};
	WAVEHDR mHeaders[kOutputBufferCount]{};
	std::vector<int16_t> mBuffers[kOutputBufferCount];
	RenderCallback mRender;
	std::thread mWorker;
	std::atomic<bool> mRunning{ false };
	bool mPaused = false;
};

} // namespace

namespace Sexy
{

std::unique_ptr<AudioOutputDevice> CreatePlatformAudioOutputDevice()
{
	return std::make_unique<WaveOutDevice>();
}

} // namespace Sexy
