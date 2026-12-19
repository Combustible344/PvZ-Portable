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

#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

using namespace Sexy;

namespace
{

constexpr int kOutputSampleRate = 44100;
constexpr int kOutputChannels = 2;
constexpr int kOutputFramesPerBuffer = 1024;
constexpr int kOutputBufferCount = 4;

class OpenSLESDevice final : public AudioOutputDevice
{
public:
	using RenderCallback = std::function<void(int16_t*, size_t)>;

	~OpenSLESDevice() override { Stop(); }

	bool Start(RenderCallback theCallback) override
	{
		if (mPlayerObject != nullptr)
			return true;
		mRender = std::move(theCallback);

		if (slCreateEngine(&mEngineObject, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS)
		{
			mEngineObject = nullptr;
			LogInfoLn("Audio: slCreateEngine failed");
			return false;
		}
		if ((*mEngineObject)->Realize(mEngineObject, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS
			|| (*mEngineObject)->GetInterface(mEngineObject, SL_IID_ENGINE, &mEngine) != SL_RESULT_SUCCESS)
		{
			LogInfoLn("Audio: OpenSL ES engine initialization failed");
			Stop();
			return false;
		}
		if ((*mEngine)->CreateOutputMix(mEngine, &mOutputMixObject, 0, nullptr, nullptr) != SL_RESULT_SUCCESS
			|| (*mOutputMixObject)->Realize(mOutputMixObject, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
		{
			LogInfoLn("Audio: OpenSL ES output mix creation failed");
			Stop();
			return false;
		}

		SLDataFormat_PCM aFormat{};
		aFormat.formatType = SL_DATAFORMAT_PCM;
		aFormat.numChannels = kOutputChannels;
		aFormat.samplesPerSec = SL_SAMPLINGRATE_44_1;
		aFormat.bitsPerSample = SL_PCMSAMPLEFORMAT_FIXED_16;
		aFormat.containerSize = SL_PCMSAMPLEFORMAT_FIXED_16;
		aFormat.channelMask = SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT;
		aFormat.endianness = SL_BYTEORDER_LITTLEENDIAN;

		SLDataLocator_AndroidSimpleBufferQueue aQueueLocator{
			SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, kOutputBufferCount };
		SLDataSource aSource{ &aQueueLocator, &aFormat };
		SLDataLocator_OutputMix aSinkLocator{ SL_DATALOCATOR_OUTPUTMIX, mOutputMixObject };
		SLDataSink aSink{ &aSinkLocator, nullptr };
		const SLInterfaceID aInterfaceIds[] = { SL_IID_ANDROIDSIMPLEBUFFERQUEUE };
		const SLboolean aRequiredInterfaces[] = { SL_BOOLEAN_TRUE };

		if ((*mEngine)->CreateAudioPlayer(mEngine, &mPlayerObject, &aSource, &aSink,
			1, aInterfaceIds, aRequiredInterfaces) != SL_RESULT_SUCCESS
			|| (*mPlayerObject)->Realize(mPlayerObject, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS
			|| (*mPlayerObject)->GetInterface(mPlayerObject, SL_IID_PLAY, &mPlay) != SL_RESULT_SUCCESS
			|| (*mPlayerObject)->GetInterface(mPlayerObject, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &mBufferQueue) != SL_RESULT_SUCCESS)
		{
			LogInfoLn("Audio: OpenSL ES audio player creation failed");
			Stop();
			return false;
		}
		if ((*mBufferQueue)->RegisterCallback(mBufferQueue, BufferQueueCallback, this) != SL_RESULT_SUCCESS)
		{
			LogInfoLn("Audio: OpenSL ES buffer queue callback registration failed");
			Stop();
			return false;
		}

		mNextBufferIndex = 0;
		mPaused = false;
		mRunning = true;
		for (int i = 0; i < kOutputBufferCount; ++i)
		{
			mBuffers[i].assign(static_cast<size_t>(kOutputFramesPerBuffer) * kOutputChannels, 0);
			if (!RenderAndEnqueue())
			{
				Stop();
				return false;
			}
		}
		if ((*mPlay)->SetPlayState(mPlay, SL_PLAYSTATE_PLAYING) != SL_RESULT_SUCCESS)
		{
			LogInfoLn("Audio: OpenSL ES failed to start playback");
			Stop();
			return false;
		}
		return true;
	}

	void Stop() override
	{
		mRunning = false;
		if (mPlayerObject != nullptr)
		{
			if (mPlay != nullptr)
				(*mPlay)->SetPlayState(mPlay, SL_PLAYSTATE_STOPPED);
			if (mBufferQueue != nullptr)
				(*mBufferQueue)->Clear(mBufferQueue);
		}
		// Wait for any callback that has already started rendering.
		{
			std::lock_guard aLock(mCallbackMutex);
		}
		if (mPlayerObject != nullptr)
			(*mPlayerObject)->Destroy(mPlayerObject);
		if (mOutputMixObject != nullptr)
			(*mOutputMixObject)->Destroy(mOutputMixObject);
		if (mEngineObject != nullptr)
			(*mEngineObject)->Destroy(mEngineObject);
		mPlayerObject = nullptr;
		mOutputMixObject = nullptr;
		mEngineObject = nullptr;
		mEngine = nullptr;
		mPlay = nullptr;
		mBufferQueue = nullptr;
		mRender = nullptr;
		mPaused = false;
		for (auto& aBuffer : mBuffers)
			aBuffer.clear();
	}

	void Pause(bool thePaused) override
	{
		if (mPlayerObject == nullptr || mPlay == nullptr || mPaused == thePaused)
			return;
		if ((*mPlay)->SetPlayState(mPlay, thePaused ? SL_PLAYSTATE_PAUSED : SL_PLAYSTATE_PLAYING) == SL_RESULT_SUCCESS)
			mPaused = thePaused;
	}

	bool IsOpen() const override { return mPlayerObject != nullptr; }

private:
	static void BufferQueueCallback(SLAndroidSimpleBufferQueueItf, void* theContext)
	{
		auto* aThis = static_cast<OpenSLESDevice*>(theContext);
		if (aThis != nullptr)
			aThis->OnBufferQueueChanged();
	}

	bool RenderAndEnqueue()
	{
		if (mBufferQueue == nullptr)
			return false;
		auto& aBuffer = mBuffers[mNextBufferIndex];
		std::fill(aBuffer.begin(), aBuffer.end(), static_cast<int16_t>(0));
		if (mRender)
			mRender(aBuffer.data(), kOutputFramesPerBuffer);
		if ((*mBufferQueue)->Enqueue(mBufferQueue, aBuffer.data(),
				aBuffer.size() * sizeof(int16_t)) != SL_RESULT_SUCCESS)
			return false;
		mNextBufferIndex = (mNextBufferIndex + 1) % kOutputBufferCount;
		return true;
	}

	void OnBufferQueueChanged()
	{
		std::lock_guard aLock(mCallbackMutex);
		if (mRunning.load())
			RenderAndEnqueue();
	}

	SLObjectItf mEngineObject = nullptr;
	SLEngineItf mEngine = nullptr;
	SLObjectItf mOutputMixObject = nullptr;
	SLObjectItf mPlayerObject = nullptr;
	SLPlayItf mPlay = nullptr;
	SLAndroidSimpleBufferQueueItf mBufferQueue = nullptr;
	std::vector<int16_t> mBuffers[kOutputBufferCount];
	RenderCallback mRender;
	std::mutex mCallbackMutex;
	std::atomic<bool> mRunning{ false };
	int mNextBufferIndex = 0;
	bool mPaused = false;
};

} // namespace

namespace Sexy
{

std::unique_ptr<AudioOutputDevice> CreatePlatformAudioOutputDevice()
{
	return std::make_unique<OpenSLESDevice>();
}

} // namespace Sexy
