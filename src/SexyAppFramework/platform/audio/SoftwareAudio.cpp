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

#include "platform/audio/SoftwareAudio.h"

#include "platform/audio/AudioOutputDevice.h"

#include <vorbis/vorbisfile.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Common.h"
#include "SexyAppBase.h"
#include "misc/Log.h"
#include "paklib/PakInterface.h"
#include "platform/Platform.h"
#include "sound/MusicInterface.h"
#include "sound/OpenMptMusic.h"
#include "sound/SoundInstance.h"
#include "sound/SoundManager.h"

using namespace Sexy;

namespace
{

constexpr int kOutputSampleRate = 44100;
constexpr int kOutputChannels = 2;
constexpr int kOutputFramesPerBuffer = 1024;
constexpr int kOutputBufferCount = 4;

struct DecodedAudio
{
	std::vector<float> samples; // interleaved stereo
	int sampleRate = kOutputSampleRate;

	size_t FrameCount() const { return samples.size() / 2; }
	int DurationMs() const
	{
		return sampleRate > 0 ? static_cast<int>(FrameCount() * 1000 / static_cast<size_t>(sampleRate)) : 0;
	}
};

std::string LowerExtension(std::string_view theText)
{
	std::string aResult(theText);
	std::transform(aResult.begin(), aResult.end(), aResult.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	while (!aResult.empty() && aResult.front() == '.')
		aResult.erase(aResult.begin());
	return aResult;
}

bool ReadPakFileBytes(const std::string& theFileName, std::vector<uint8_t>& theData)
{
	auto aFile = OpenPakFile(theFileName.c_str(), "rb");
	if (!aFile)
		return false;
	p_fseek(aFile.get(), 0, SEEK_END);
	const size_t aSize = static_cast<size_t>(p_ftell(aFile.get()));
	p_fseek(aFile.get(), 0, SEEK_SET);
	theData.resize(aSize);
	return aSize == 0 || p_fread(theData.data(), 1, static_cast<int>(aSize), aFile.get()) == aSize;
}

bool ReadDiskFileBytes(const std::string& theFileName, std::vector<uint8_t>& theData)
{
	std::ifstream aFile(theFileName, std::ios::binary);
	if (!aFile)
		return false;
	aFile.seekg(0, std::ios::end);
	const auto aSize = aFile.tellg();
	if (aSize < 0)
		return false;
	aFile.seekg(0, std::ios::beg);
	theData.resize(static_cast<size_t>(aSize));
	return aSize == 0 || static_cast<bool>(aFile.read(reinterpret_cast<char*>(theData.data()), aSize));
}

struct OggMemorySource
{
	const uint8_t* data = nullptr;
	size_t size = 0;
	size_t position = 0;
};

size_t OggReadCallback(void* theDestination, size_t theSize, size_t theCount, void* theSource)
{
	auto* aSource = static_cast<OggMemorySource*>(theSource);
	if (theSize == 0 || theCount == 0)
		return 0;
	const size_t aRemaining = aSource->size - aSource->position;
	const size_t aWanted = theSize * theCount;
	const size_t aBytes = std::min(aWanted, aRemaining);
	std::memcpy(theDestination, aSource->data + aSource->position, aBytes);
	aSource->position += aBytes;
	return aBytes / theSize;
}

int OggSeekCallback(void* theSource, ogg_int64_t theOffset, int theWhence)
{
	auto* aSource = static_cast<OggMemorySource*>(theSource);
	ogg_int64_t aPosition = 0;
	if (theWhence == SEEK_SET)
		aPosition = theOffset;
	else if (theWhence == SEEK_CUR)
		aPosition = static_cast<ogg_int64_t>(aSource->position) + theOffset;
	else if (theWhence == SEEK_END)
		aPosition = static_cast<ogg_int64_t>(aSource->size) + theOffset;
	else
		return -1;
	if (aPosition < 0)
		return -1;
	if (static_cast<size_t>(aPosition) > aSource->size)
		aPosition = static_cast<ogg_int64_t>(aSource->size);
	aSource->position = static_cast<size_t>(aPosition);
	return 0;
}

int OggCloseCallback(void*)
{
	return 0;
}

long OggTellCallback(void* theSource)
{
	return static_cast<long>(static_cast<OggMemorySource*>(theSource)->position);
}

bool DecodeOgg(const uint8_t* theData, size_t theSize, DecodedAudio& theAudio)
{
	OggMemorySource aSource{ theData, theSize, 0 };
	ov_callbacks aCallbacks{ &OggReadCallback, &OggSeekCallback, &OggCloseCallback, &OggTellCallback };
	OggVorbis_File aFile;
	const int anOpenResult = ov_open_callbacks(&aSource, &aFile, nullptr, 0, aCallbacks);
	if (anOpenResult != 0)
	{
		LogInfoLn("Audio: ov_open_callbacks failed ({}) for {} bytes of OGG data", anOpenResult, theSize);
		return false;
	}

	vorbis_info* aInfo = ov_info(&aFile, -1);
	if (aInfo == nullptr || aInfo->channels <= 0 || aInfo->rate <= 0)
	{
		LogInfoLn("Audio: ov_info invalid (ptr={}, ch={}, rate={})", aInfo != nullptr, aInfo != nullptr ? aInfo->channels : 0, aInfo != nullptr ? aInfo->rate : 0);
		ov_clear(&aFile);
		return false;
	}

	const int aChannels = aInfo->channels;
	theAudio.samples.clear();
	theAudio.sampleRate = aInfo->rate;

	for (;;)
	{
		float** aPcm = nullptr;
		int aBitstream = 0;
		const long aFrames = ov_read_float(&aFile, &aPcm, 4096, &aBitstream);
		if (aFrames <= 0)
			break;
		if (aPcm == nullptr || aPcm[0] == nullptr)
			continue;

		for (long i = 0; i < aFrames; ++i)
		{
			const float aLeft = aPcm[0][i];
			const float aRight = aChannels > 1 ? aPcm[1][i] : aLeft;
			theAudio.samples.push_back(aLeft);
			theAudio.samples.push_back(aRight);
		}
	}

	ov_clear(&aFile);
	return !theAudio.samples.empty();
}

uint32_t ReadBE32(const uint8_t* theData)
{
	return (static_cast<uint32_t>(theData[0]) << 24) | (static_cast<uint32_t>(theData[1]) << 16)
		| (static_cast<uint32_t>(theData[2]) << 8) | static_cast<uint32_t>(theData[3]);
}

float DecodeMuLaw(uint8_t theByte)
{
	theByte = static_cast<uint8_t>(~theByte);
	int aSample = ((theByte & 0x0F) << 3) + 0x84;
	aSample <<= (theByte & 0x70) >> 4;
	aSample = (theByte & 0x80) ? (0x84 - aSample) : (aSample - 0x84);
	return static_cast<float>(aSample) / 32768.0f;
}

bool DecodeAu(const uint8_t* theData, size_t theSize, DecodedAudio& theAudio)
{
	if (theSize < 24 || std::memcmp(theData, ".snd", 4) != 0)
		return false;
	const uint32_t aOffset = ReadBE32(theData + 4);
	const uint32_t aDataSize = ReadBE32(theData + 8);
	const uint32_t aEncoding = ReadBE32(theData + 12);
	const uint32_t aSampleRate = ReadBE32(theData + 16);
	const uint32_t aChannels = ReadBE32(theData + 20);
	if (aChannels == 0 || aChannels > 8 || aSampleRate == 0 || aOffset < 24 || aOffset >= theSize)
		return false;

	size_t aAvailable = theSize - aOffset;
	if (aDataSize != 0xFFFFFFFFu && aDataSize < aAvailable)
		aAvailable = aDataSize;
	const uint8_t* aPayload = theData + aOffset;
	theAudio.samples.clear();
	theAudio.sampleRate = static_cast<int>(aSampleRate);

	const size_t aBytesPerSample = aEncoding == 1 || aEncoding == 2 ? 1 : (aEncoding == 3 ? 2 : 0);
	if (aBytesPerSample == 0)
		return false;
	const size_t aFrames = aAvailable / (aBytesPerSample * aChannels);
	theAudio.samples.reserve(aFrames * 2);
	for (size_t i = 0; i < aFrames; ++i)
	{
		float aValues[8]{};
		for (uint32_t c = 0; c < aChannels; ++c)
		{
			const size_t aPos = i * aChannels + c;
			if (aEncoding == 1)
				aValues[c] = DecodeMuLaw(aPayload[aPos]);
			else if (aEncoding == 2)
				aValues[c] = (static_cast<int>(aPayload[aPos]) - 128) / 128.0f;
			else
			{
				const int16_t aValue = static_cast<int16_t>((static_cast<uint16_t>(aPayload[aPos * 2]) << 8) | aPayload[aPos * 2 + 1]);
				aValues[c] = aValue / 32768.0f;
			}
		}
		theAudio.samples.push_back(aValues[0]);
		theAudio.samples.push_back(aChannels > 1 ? aValues[1] : aValues[0]);
	}
	return !theAudio.samples.empty();
}

bool DecodeAudioFromMemory(const uint8_t* theData, size_t theSize, std::string_view theExtension, DecodedAudio& theAudio)
{
	if (theData == nullptr || theSize == 0)
		return false;
	const std::string anExtension = LowerExtension(theExtension);
	if (anExtension == "ogg" || anExtension.empty())
	{
		if (DecodeOgg(theData, theSize, theAudio))
			return true;
	}
	if (anExtension == "au" || anExtension.empty())
	{
		if (DecodeAu(theData, theSize, theAudio))
			return true;
	}
	return false;
}

// ---------------------------------------------------------------------------
// Registered platform PCM outputs for the software mixer.
// ---------------------------------------------------------------------------

std::mutex gAudioDevicesMutex;
std::vector<AudioOutputDevice*> gAudioDevices;

void RegisterAudioDevice(AudioOutputDevice* theDevice)
{
	if (theDevice == nullptr)
		return;
	std::lock_guard aLock(gAudioDevicesMutex);
	gAudioDevices.push_back(theDevice);
}

void UnregisterAudioDevice(AudioOutputDevice* theDevice)
{
	std::lock_guard aLock(gAudioDevicesMutex);
	gAudioDevices.erase(std::remove(gAudioDevices.begin(), gAudioDevices.end(), theDevice), gAudioDevices.end());
}

// ---------------------------------------------------------------------------
// Sound effects.
// ---------------------------------------------------------------------------

class SoftwareSoundInstance;
class SoftwareSoundManager;

struct SoundSource
{
	std::shared_ptr<DecodedAudio> data;
	int durationMs = 0;
};

class SoftwareSoundManager final : public SoundManager
{
	friend class SoftwareSoundInstance;

public:
	explicit SoftwareSoundManager(std::unique_ptr<AudioOutputDevice> theOutput);
	~SoftwareSoundManager() override;

	bool Initialized() override;

	bool LoadSound(intptr_t theSfxID, const std::string& theFilename) override;
	intptr_t LoadSound(const std::string& theFilename) override;
	void ReleaseSound(intptr_t theSfxID) override;

	void SetVolume(double theVolume) override;
	bool SetBaseVolume(intptr_t theSfxID, double theBaseVolume) override;
	bool SetBasePan(intptr_t theSfxID, int theBasePan) override;

	SoundInstance* GetSoundInstance(intptr_t theSfxID) override;

	void ReleaseSounds() override;
	void ReleaseChannels() override;

	double GetMasterVolume() override;
	void SetMasterVolume(double theVolume) override;

	void Flush() override;
	void StopAllSounds() override;
	intptr_t GetFreeSoundId() override;
	int GetNumSounds() override;

private:
	bool DecodeSound(intptr_t theSfxID, const std::string& theFilename);
	void FillAudio(int16_t* theOutput, size_t theFrames);
	int FindFreeChannel();
	void ReleaseFreeChannels();

	std::array<SoundSource, MAX_SOURCE_SOUNDS> mSources;
	std::array<std::string, MAX_SOURCE_SOUNDS> mSourceFileNames;
	std::array<double, MAX_SOURCE_SOUNDS> mBaseVolumes;
	std::array<int, MAX_SOURCE_SOUNDS> mBasePans;
	std::array<std::unique_ptr<SoftwareSoundInstance>, MAX_CHANNELS> mPlayingSounds;

	std::recursive_mutex mMutex;
	double mMasterVolume = 1.0;
	double mMixerGain = 1.0;
	uint64_t mLastReleaseTick = 0;
	std::unique_ptr<AudioOutputDevice> mOutput;
};

class SoftwareSoundInstance final : public SoundInstance
{
	friend class SoftwareSoundManager;

public:
	SoftwareSoundInstance(SoftwareSoundManager* theSoundManager, intptr_t theSfxID);
	~SoftwareSoundInstance() override;

	void Release() override;
	void SetBaseVolume(double theBaseVolume) override;
	void SetBasePan(int theBasePan) override;
	void AdjustPitch(double theNumSteps) override;
	void SetVolume(double theVolume) override;
	void SetPan(int thePosition) override;

	bool Play(bool looping, bool autoRelease) override;
	void Stop() override;
	bool IsPlaying() override;
	bool IsReleased() override;
	double GetVolume() override;

private:
	void MixInto(float* theOutput, size_t theFrames);

	SoftwareSoundManager* mSoundManagerP = nullptr;
	intptr_t mSfxID = -1;
	bool mActive = false;
	bool mAutoRelease = false;
	bool mHasPlayed = false;
	bool mReleased = false;
	bool mLooping = false;
	int mBasePan = 0;
	int mPan = 0;
	double mBaseVolume = 1.0;
	double mVolume = 1.0;
	float mPitch = 1.0f;
	double mPosition = 0.0;
	int mDurationMs = 0;
	uint32_t mDemoEndUpdateCount = 0;
	bool mDemoLooping = false;
};

SoftwareSoundManager::SoftwareSoundManager(std::unique_ptr<AudioOutputDevice> theOutput)
	: mOutput(std::move(theOutput))
{
	for (int i = 0; i < MAX_SOURCE_SOUNDS; ++i)
	{
		mBaseVolumes[i] = 1.0;
		mBasePans[i] = 0;
	}
	if (mOutput != nullptr)
	{
		RegisterAudioDevice(mOutput.get());
		mOutput->Start([this](int16_t* theOutput, size_t theFrames) { FillAudio(theOutput, theFrames); });
	}
}

SoftwareSoundManager::~SoftwareSoundManager()
{
	if (mOutput != nullptr)
	{
		mOutput->Stop();
		UnregisterAudioDevice(mOutput.get());
	}
	ReleaseChannels();
	ReleaseSounds();
}

bool SoftwareSoundManager::Initialized()
{
	return mOutput != nullptr && mOutput->IsOpen();
}

bool SoftwareSoundManager::DecodeSound(intptr_t theSfxID, const std::string& theFilename)
{
	for (const char* aFormat : { ".ogg", ".au" })
	{
		std::vector<uint8_t> aData;
		if (!ReadPakFileBytes(theFilename + aFormat, aData))
			continue;
		auto aAudio = std::make_shared<DecodedAudio>();
		if (!DecodeAudioFromMemory(aData.data(), aData.size(), aFormat, *aAudio))
		{
			LogInfoLn("Audio: failed to decode {}{}", theFilename, aFormat);
			continue;
		}
		mSources[theSfxID].data = std::move(aAudio);
		mSources[theSfxID].durationMs = mSources[theSfxID].data->DurationMs();
		return true;
	}
	return false;
}

bool SoftwareSoundManager::LoadSound(intptr_t theSfxID, const std::string& theFilename)
{
	if (theSfxID < 0 || theSfxID >= MAX_SOURCE_SOUNDS)
		return false;
	std::scoped_lock aLock(mMutex);
	ReleaseSound(theSfxID);
	mSourceFileNames[theSfxID] = theFilename;
	if (!Initialized())
		return true;
	if (DecodeSound(theSfxID, theFilename))
		return true;
	mSourceFileNames[theSfxID].clear();
	return false;
}

intptr_t SoftwareSoundManager::LoadSound(const std::string& theFilename)
{
	std::scoped_lock aLock(mMutex);
	for (intptr_t i = 0; i < MAX_SOURCE_SOUNDS; ++i)
		if (mSourceFileNames[i] == theFilename)
			return i;
	for (intptr_t i = MAX_SOURCE_SOUNDS - 1; i >= 0; --i)
	{
		if (mSources[i].data == nullptr && mSourceFileNames[i].empty())
		{
			if (!LoadSound(i, theFilename))
				return -1;
			return i;
		}
	}
	return -1;
}

void SoftwareSoundManager::ReleaseSound(intptr_t theSfxID)
{
	if (theSfxID < 0 || theSfxID >= MAX_SOURCE_SOUNDS)
		return;
	std::scoped_lock aLock(mMutex);
	mSources[theSfxID].data.reset();
	mSources[theSfxID].durationMs = 0;
	mSourceFileNames[theSfxID].clear();
}

void SoftwareSoundManager::SetVolume(double theVolume)
{
	std::scoped_lock aLock(mMutex);
	mMasterVolume = theVolume;
}

bool SoftwareSoundManager::SetBaseVolume(intptr_t theSfxID, double theBaseVolume)
{
	if (theSfxID < 0 || theSfxID >= MAX_SOURCE_SOUNDS)
		return false;
	std::scoped_lock aLock(mMutex);
	mBaseVolumes[theSfxID] = theBaseVolume;
	return true;
}

bool SoftwareSoundManager::SetBasePan(intptr_t theSfxID, int theBasePan)
{
	if (theSfxID < 0 || theSfxID >= MAX_SOURCE_SOUNDS)
		return false;
	std::scoped_lock aLock(mMutex);
	mBasePans[theSfxID] = theBasePan;
	return true;
}

SoundInstance* SoftwareSoundManager::GetSoundInstance(intptr_t theSfxID)
{
	if (theSfxID < 0 || theSfxID >= MAX_SOURCE_SOUNDS)
		return nullptr;
	std::scoped_lock aLock(mMutex);
	const int aFreeChannel = FindFreeChannel();
	if (aFreeChannel < 0)
		return nullptr;
	if (mSources[theSfxID].data == nullptr)
		return nullptr;

	mPlayingSounds[aFreeChannel] = std::make_unique<SoftwareSoundInstance>(this, theSfxID);
	mPlayingSounds[aFreeChannel]->SetBasePan(mBasePans[theSfxID]);
	mPlayingSounds[aFreeChannel]->SetBaseVolume(mBaseVolumes[theSfxID]);
	return mPlayingSounds[aFreeChannel].get();
}

void SoftwareSoundManager::ReleaseSounds()
{
	std::scoped_lock aLock(mMutex);
	for (int i = 0; i < MAX_SOURCE_SOUNDS; ++i)
	{
		mSources[i].data.reset();
		mSources[i].durationMs = 0;
		mSourceFileNames[i].clear();
	}
}

void SoftwareSoundManager::ReleaseChannels()
{
	std::scoped_lock aLock(mMutex);
	for (auto& aSound : mPlayingSounds)
		aSound.reset();
}

double SoftwareSoundManager::GetMasterVolume()
{
	return mMixerGain;
}

void SoftwareSoundManager::SetMasterVolume(double theVolume)
{
	std::scoped_lock aLock(mMutex);
	mMixerGain = theVolume;
}

void SoftwareSoundManager::Flush()
{
}

void SoftwareSoundManager::StopAllSounds()
{
	std::scoped_lock aLock(mMutex);
	for (auto& aSound : mPlayingSounds)
	{
		if (aSound != nullptr)
		{
			const bool isAutoRelease = aSound->mAutoRelease;
			aSound->Stop();
			aSound->mAutoRelease = isAutoRelease;
		}
	}
}

intptr_t SoftwareSoundManager::GetFreeSoundId()
{
	std::scoped_lock aLock(mMutex);
	for (intptr_t i = 0; i < MAX_SOURCE_SOUNDS; ++i)
		if (mSources[i].data == nullptr && mSourceFileNames[i].empty())
			return i;
	return -1;
}

int SoftwareSoundManager::GetNumSounds()
{
	std::scoped_lock aLock(mMutex);
	int aCount = 0;
	for (int i = 0; i < MAX_SOURCE_SOUNDS; ++i)
		if (mSources[i].data != nullptr)
			++aCount;
	return aCount;
}

int SoftwareSoundManager::FindFreeChannel()
{
	const uint64_t aTick = PlatformGetTicks();
	if (aTick - mLastReleaseTick > 1000)
	{
		ReleaseFreeChannels();
		mLastReleaseTick = aTick;
	}
	for (int i = 0; i < MAX_CHANNELS; ++i)
	{
		if (mPlayingSounds[i] == nullptr)
			return i;
		if (mPlayingSounds[i]->IsReleased())
		{
			mPlayingSounds[i].reset();
			return i;
		}
	}
	return -1;
}

void SoftwareSoundManager::ReleaseFreeChannels()
{
	for (auto& aSound : mPlayingSounds)
		if (aSound != nullptr && aSound->IsReleased())
			aSound.reset();
}

void SoftwareSoundManager::FillAudio(int16_t* theOutput, size_t theFrames)
{
	std::scoped_lock aLock(mMutex);
	std::fill(theOutput, theOutput + theFrames * kOutputChannels, static_cast<int16_t>(0));
	std::vector<float> aMix(theFrames * kOutputChannels, 0.0f);
	for (auto& aSound : mPlayingSounds)
		if (aSound != nullptr)
			aSound->MixInto(aMix.data(), theFrames);

	for (size_t i = 0; i < theFrames * kOutputChannels; ++i)
	{
		const float aSample = std::clamp(aMix[i], -1.0f, 1.0f);
		theOutput[i] = static_cast<int16_t>(std::lround(aSample * 32767.0f));
	}
}

SoftwareSoundInstance::SoftwareSoundInstance(SoftwareSoundManager* theSoundManager, intptr_t theSfxID)
	: mSoundManagerP(theSoundManager)
	, mSfxID(theSfxID)
{
	std::scoped_lock aLock(theSoundManager->mMutex);
	if (mSfxID >= 0 && mSfxID < MAX_SOURCE_SOUNDS)
		mDurationMs = theSoundManager->mSources[mSfxID].durationMs;
}

SoftwareSoundInstance::~SoftwareSoundInstance()
{
	Stop();
}

void SoftwareSoundInstance::Release()
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	Stop();
	mReleased = true;
}

void SoftwareSoundInstance::SetBaseVolume(double theBaseVolume)
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	mBaseVolume = theBaseVolume;
}

void SoftwareSoundInstance::SetBasePan(int theBasePan)
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	mBasePan = theBasePan;
}

void SoftwareSoundInstance::AdjustPitch(double theNumSteps)
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	mPitch = powf(1.0594630943592952645618252949463, static_cast<float>(theNumSteps));
}

void SoftwareSoundInstance::SetVolume(double theVolume)
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	mVolume = theVolume;
}

void SoftwareSoundInstance::SetPan(int thePosition)
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	mPan = thePosition;
}

bool SoftwareSoundInstance::Play(bool looping, bool autoRelease)
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	Stop();

	mHasPlayed = true;
	mAutoRelease = autoRelease;
	mLooping = looping;

	if (mSfxID < 0 || mSfxID >= MAX_SOURCE_SOUNDS || mSoundManagerP->mSources[mSfxID].data == nullptr)
		return false;
	mDurationMs = mSoundManagerP->mSources[mSfxID].durationMs;
	mPosition = 0.0;

	if (gSexyAppBase != nullptr && gSexyAppBase->IsInDemoMode())
	{
		mDemoLooping = looping;
		mDemoEndUpdateCount = gSexyAppBase->mUpdateCount
			+ static_cast<uint32_t>(mDurationMs / (10.0 * mPitch)) + 1;
	}

	mActive = true;
	return true;
}

void SoftwareSoundInstance::Stop()
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	mDemoEndUpdateCount = 0;
	mActive = false;
	mAutoRelease = false;
	mLooping = false;
}

bool SoftwareSoundInstance::IsPlaying()
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	if (gSexyAppBase != nullptr && gSexyAppBase->IsInDemoMode())
	{
		if (!mHasPlayed || mDemoEndUpdateCount == 0)
			return false;
		if (mDemoLooping)
			return true;
		return gSexyAppBase->mUpdateCount < mDemoEndUpdateCount;
	}
	return mHasPlayed && mActive;
}

bool SoftwareSoundInstance::IsReleased()
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	if (!mReleased && mAutoRelease && mHasPlayed && !IsPlaying())
		Release();
	return mReleased;
}

double SoftwareSoundInstance::GetVolume()
{
	std::scoped_lock aLock(mSoundManagerP->mMutex);
	return mVolume;
}

void SoftwareSoundInstance::MixInto(float* theOutput, size_t theFrames)
{
	if (!mActive || mSfxID < 0 || mSfxID >= MAX_SOURCE_SOUNDS)
		return;
	auto aSource = mSoundManagerP->mSources[mSfxID].data;
	if (aSource == nullptr || aSource->samples.empty() || aSource->sampleRate <= 0)
		return;

	const size_t aSourceFrames = aSource->FrameCount();
	const double aStep = static_cast<double>(aSource->sampleRate) / kOutputSampleRate * static_cast<double>(mPitch);
	const float aGain = static_cast<float>(mBaseVolume * mVolume * mSoundManagerP->mMasterVolume * mSoundManagerP->mMixerGain);
	const float* aSamples = aSource->samples.data();

	for (size_t i = 0; i < theFrames; ++i)
	{
		if (mPosition >= static_cast<double>(aSourceFrames))
		{
			if (mLooping)
			{
				mPosition = std::fmod(mPosition, static_cast<double>(aSourceFrames));
			}
			else
			{
				mActive = false;
				break;
			}
		}

		const size_t aIndex = static_cast<size_t>(mPosition);
		const double aFraction = mPosition - static_cast<double>(aIndex);
		const float aLeft = aSamples[aIndex * 2];
		const float aRight = aSamples[aIndex * 2 + 1];
		float aNextLeft = aLeft;
		float aNextRight = aRight;
		if (aIndex + 1 < aSourceFrames)
		{
			aNextLeft = aSamples[(aIndex + 1) * 2];
			aNextRight = aSamples[(aIndex + 1) * 2 + 1];
		}
		theOutput[i * 2] += (aLeft + (aNextLeft - aLeft) * static_cast<float>(aFraction)) * aGain;
		theOutput[i * 2 + 1] += (aRight + (aNextRight - aRight) * static_cast<float>(aFraction)) * aGain;
		mPosition += aStep;
	}
}

// ---------------------------------------------------------------------------
// Music interface (OpenMPT tracker modules and decoded OGG/AU fallback).
// ---------------------------------------------------------------------------

struct SoftwareMusicEntry
{
	std::unique_ptr<OpenMptMusic> mOpenMpt;
	std::shared_ptr<DecodedAudio> mAudio;
	bool mActive = false;
	bool mPaused = false;
	bool mLoop = true;
	double mPosition = 0.0;
	double mVolume = 0.0;
	double mVolumeAdd = 0.0;
	double mVolumeCap = 1.0;
	bool mStopOnFade = false;
};

class SoftwareMusicInterface final : public MusicInterface
{
public:
	explicit SoftwareMusicInterface(std::unique_ptr<AudioOutputDevice> theOutput);
	~SoftwareMusicInterface() override;

	bool LoadMusic(int theSongId, const std::string& theFileName) override;
	void PlayMusic(int theSongId, int theOffset = 0, bool noLoop = false) override;
	void StopMusic(int theSongId) override;
	void PauseMusic(int theSongId) override;
	void ResumeMusic(int theSongId) override;
	void StopAllMusic() override;

	void UnloadMusic(int theSongId) override;
	void UnloadAllMusic() override;
	void PauseAllMusic() override;
	void ResumeAllMusic() override;

	void FadeIn(int theSongId, int theOffset = -1, double theSpeed = 0.002, bool noLoop = false) override;
	void FadeOut(int theSongId, bool stopSong = true, double theSpeed = 0.004) override;
	void FadeOutAll(bool stopSong = true, double theSpeed = 0.004) override;
	void SetSongVolume(int theSongId, double theVolume) override;
	void SetSongMaxVolume(int theSongId, double theMaxVolume) override;
	bool IsPlaying(int theSongId) override;

	void SetVolume(double theVolume) override;
	void SetMusicAmplify(int theSongId, double theAmp) override;
	void Update() override;

	bool LoadMusicFromMemory(int theSongId, const void* theData, size_t theSize, std::string_view theExtension) override;
	bool IsLoaded(int theSongId) override;
	int GetMusicOrder(int theSongId) override;
	bool JumpToOrder(int theSongId, int thePackedOrder) override;
	bool SetChannelVolume(int theSongId, int theChannel, double theVolume) override;

private:
	void StartMusic(SoftwareMusicEntry& theMusic, int theOffset, bool noLoop);
	void FillAudio(int16_t* theOutput, size_t theFrames);

	std::map<int, SoftwareMusicEntry> mMusicMap;
	std::recursive_mutex mMusicMapMutex;
	float mGlobalVolume = 1.0f;
	std::unique_ptr<AudioOutputDevice> mOutput;
};

SoftwareMusicInterface::SoftwareMusicInterface(std::unique_ptr<AudioOutputDevice> theOutput)
	: mOutput(std::move(theOutput))
{
	if (mOutput != nullptr)
	{
		RegisterAudioDevice(mOutput.get());
		mOutput->Start([this](int16_t* theOutput, size_t theFrames) { FillAudio(theOutput, theFrames); });
	}
}

SoftwareMusicInterface::~SoftwareMusicInterface()
{
	if (mOutput != nullptr)
	{
		mOutput->Stop();
		UnregisterAudioDevice(mOutput.get());
	}
	mMusicMap.clear();
}

void SoftwareMusicInterface::StartMusic(SoftwareMusicEntry& theMusic, int theOffset, bool noLoop)
{
	theMusic.mPaused = false;
	theMusic.mActive = true;
	if (theMusic.mOpenMpt != nullptr)
	{
		theMusic.mOpenMpt->SetLooping(!noLoop);
		theMusic.mOpenMpt->Rewind(theOffset);
	}
	else
	{
		theMusic.mLoop = !noLoop;
		theMusic.mPosition = 0.0;
	}
}

bool SoftwareMusicInterface::LoadMusic(int theSongId, const std::string& theFileName)
{
	std::scoped_lock aLock(mMusicMapMutex);
	if (mMusicMap.contains(theSongId))
		return true;

	std::string anExtension;
	const size_t aDot = theFileName.find_last_of('.');
	if (aDot != std::string::npos)
		anExtension = LowerExtension(theFileName.substr(aDot + 1));

	std::vector<uint8_t> aData;
	std::string aCandidate = theFileName;
	if (anExtension.empty())
	{
		for (const char* aFormat : { ".mo3", ".ogg", ".au" })
		{
			if (ReadPakFileBytes(theFileName + aFormat, aData) || ReadDiskFileBytes(theFileName + aFormat, aData))
			{
				anExtension = aFormat + 1;
				break;
			}
		}
	}
	else if (!ReadPakFileBytes(aCandidate, aData))
	{
		ReadDiskFileBytes(aCandidate, aData);
	}

	if (aData.empty() || anExtension.empty())
		return false;
	return LoadMusicFromMemory(theSongId, aData.data(), aData.size(), anExtension);
}

bool SoftwareMusicInterface::LoadMusicFromMemory(int theSongId, const void* theData, size_t theSize, std::string_view theExtension)
{
	std::scoped_lock aLock(mMusicMapMutex);
	if (theData == nullptr || theSize == 0)
		return false;
	if (mMusicMap.contains(theSongId))
		return true;

	SoftwareMusicEntry anEntry;
	const std::string anExtension = LowerExtension(theExtension);
	if (anExtension == "mo3")
	{
		anEntry.mOpenMpt = std::make_unique<OpenMptMusic>();
		if (!anEntry.mOpenMpt->Load(theData, theSize, kOutputSampleRate))
			return false;
	}
	else
	{
		anEntry.mAudio = std::make_shared<DecodedAudio>();
		if (!DecodeAudioFromMemory(static_cast<const uint8_t*>(theData), theSize, anExtension, *anEntry.mAudio))
			return false;
	}

	mMusicMap.emplace(theSongId, std::move(anEntry));
	return true;
}

bool SoftwareMusicInterface::IsLoaded(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	return mMusicMap.contains(theSongId);
}

void SoftwareMusicInterface::PlayMusic(int theSongId, int theOffset, bool noLoop)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr == mMusicMap.end())
		return;
	SoftwareMusicEntry& aMusic = anItr->second;
	aMusic.mVolume = aMusic.mVolumeCap;
	aMusic.mVolumeAdd = 0.0;
	aMusic.mStopOnFade = noLoop;
	StartMusic(aMusic, theOffset, noLoop);
}

void SoftwareMusicInterface::StopMusic(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr != mMusicMap.end())
	{
		anItr->second.mVolume = 0.0;
		anItr->second.mActive = false;
		anItr->second.mPaused = false;
	}
}

void SoftwareMusicInterface::PauseMusic(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr != mMusicMap.end() && anItr->second.mActive)
		anItr->second.mPaused = true;
}

void SoftwareMusicInterface::ResumeMusic(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr != mMusicMap.end())
		anItr->second.mPaused = false;
}

void SoftwareMusicInterface::StopAllMusic()
{
	std::scoped_lock aLock(mMusicMapMutex);
	for (auto& [aId, aMusic] : mMusicMap)
	{
		aMusic.mVolume = 0.0;
		aMusic.mActive = false;
		aMusic.mPaused = false;
	}
}

void SoftwareMusicInterface::UnloadMusic(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	StopMusic(theSongId);
	mMusicMap.erase(theSongId);
}

void SoftwareMusicInterface::UnloadAllMusic()
{
	std::scoped_lock aLock(mMusicMapMutex);
	StopAllMusic();
	mMusicMap.clear();
}

void SoftwareMusicInterface::PauseAllMusic()
{
	std::scoped_lock aLock(mMusicMapMutex);
	for (auto& [aId, aMusic] : mMusicMap)
		if (aMusic.mActive)
			aMusic.mPaused = true;
}

void SoftwareMusicInterface::ResumeAllMusic()
{
	std::scoped_lock aLock(mMusicMapMutex);
	for (auto& [aId, aMusic] : mMusicMap)
		if (aMusic.mActive)
			aMusic.mPaused = false;
}

void SoftwareMusicInterface::FadeIn(int theSongId, int theOffset, double theSpeed, bool noLoop)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr == mMusicMap.end())
		return;
	SoftwareMusicEntry& aMusic = anItr->second;
	aMusic.mVolumeAdd = theSpeed;
	aMusic.mStopOnFade = noLoop;
	StartMusic(aMusic, theOffset, noLoop);
}

void SoftwareMusicInterface::FadeOut(int theSongId, bool stopSong, double theSpeed)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr == mMusicMap.end())
		return;
	SoftwareMusicEntry& aMusic = anItr->second;
	if (aMusic.mVolume != 0.0)
		aMusic.mVolumeAdd = -theSpeed;
	aMusic.mStopOnFade = stopSong;
}

void SoftwareMusicInterface::FadeOutAll(bool stopSong, double theSpeed)
{
	std::scoped_lock aLock(mMusicMapMutex);
	for (auto& [aId, aMusic] : mMusicMap)
	{
		aMusic.mVolumeAdd = -theSpeed;
		aMusic.mStopOnFade = stopSong;
	}
}

void SoftwareMusicInterface::SetSongVolume(int theSongId, double theVolume)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr != mMusicMap.end())
		anItr->second.mVolume = theVolume;
}

void SoftwareMusicInterface::SetSongMaxVolume(int theSongId, double theMaxVolume)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr != mMusicMap.end())
	{
		SoftwareMusicEntry& aMusic = anItr->second;
		aMusic.mVolumeCap = theMaxVolume;
		aMusic.mVolume = std::min(aMusic.mVolume, theMaxVolume);
	}
}

bool SoftwareMusicInterface::IsPlaying(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	return anItr != mMusicMap.end() && anItr->second.mActive;
}

void SoftwareMusicInterface::SetVolume(double theVolume)
{
	std::scoped_lock aLock(mMusicMapMutex);
	mGlobalVolume = static_cast<float>(theVolume);
}

void SoftwareMusicInterface::SetMusicAmplify(int, double)
{
}

void SoftwareMusicInterface::Update()
{
	std::scoped_lock aLock(mMusicMapMutex);
	for (auto& [aId, aMusic] : mMusicMap)
	{
		if (aMusic.mVolumeAdd == 0.0)
			continue;
		aMusic.mVolume += aMusic.mVolumeAdd;
		if (aMusic.mVolume > aMusic.mVolumeCap)
		{
			aMusic.mVolume = aMusic.mVolumeCap;
			aMusic.mVolumeAdd = 0.0;
		}
		else if (aMusic.mVolume < 0.0)
		{
			aMusic.mVolume = 0.0;
			aMusic.mVolumeAdd = 0.0;
			if (aMusic.mStopOnFade)
			{
				aMusic.mActive = false;
				aMusic.mPaused = false;
			}
		}
	}
}

int SoftwareMusicInterface::GetMusicOrder(int theSongId)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr == mMusicMap.end() || anItr->second.mOpenMpt == nullptr)
		return -1;
	return anItr->second.mOpenMpt->GetOrder();
}

bool SoftwareMusicInterface::JumpToOrder(int theSongId, int thePackedOrder)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr == mMusicMap.end() || anItr->second.mOpenMpt == nullptr)
		return false;
	anItr->second.mOpenMpt->JumpToOrder(thePackedOrder);
	return true;
}

bool SoftwareMusicInterface::SetChannelVolume(int theSongId, int theChannel, double theVolume)
{
	std::scoped_lock aLock(mMusicMapMutex);
	auto anItr = mMusicMap.find(theSongId);
	if (anItr == mMusicMap.end() || anItr->second.mOpenMpt == nullptr)
		return false;
	anItr->second.mOpenMpt->SetChannelVolume(theChannel, theVolume);
	return true;
}

void SoftwareMusicInterface::FillAudio(int16_t* theOutput, size_t theFrames)
{
	std::scoped_lock aLock(mMusicMapMutex);
	std::fill(theOutput, theOutput + theFrames * kOutputChannels, static_cast<int16_t>(0));
	std::vector<float> aMix(theFrames * kOutputChannels, 0.0f);
	std::vector<float> aTemp(theFrames * kOutputChannels, 0.0f);

	for (auto& [aId, aMusic] : mMusicMap)
	{
		if (!aMusic.mActive || aMusic.mPaused)
			continue;
		const float aGain = static_cast<float>(aMusic.mVolume * mGlobalVolume);
		if (aMusic.mOpenMpt != nullptr)
		{
			std::fill(aTemp.begin(), aTemp.end(), 0.0f);
			const size_t aFrames = aMusic.mOpenMpt->Render(aTemp.data(), theFrames);
			for (size_t i = 0; i < aFrames * kOutputChannels; ++i)
				aMix[i] += aTemp[i] * aGain;
			if (aFrames < theFrames)
				aMusic.mActive = false;
		}
		else if (aMusic.mAudio != nullptr)
		{
			const auto& aSource = *aMusic.mAudio;
			if (aSource.samples.empty())
			{
				aMusic.mActive = false;
				continue;
			}
			const size_t aSourceFrames = aSource.FrameCount();
			const double aStep = static_cast<double>(aSource.sampleRate) / kOutputSampleRate;
			for (size_t i = 0; i < theFrames; ++i)
			{
				if (aMusic.mPosition >= static_cast<double>(aSourceFrames))
				{
					if (aMusic.mLoop)
						aMusic.mPosition = std::fmod(aMusic.mPosition, static_cast<double>(aSourceFrames));
					else
					{
						aMusic.mActive = false;
						break;
					}
				}
				const size_t aIndex = static_cast<size_t>(aMusic.mPosition);
				aMix[i * 2] += aSource.samples[aIndex * 2] * aGain;
				aMix[i * 2 + 1] += aSource.samples[aIndex * 2 + 1] * aGain;
				aMusic.mPosition += aStep;
			}
		}
	}

	for (size_t i = 0; i < theFrames * kOutputChannels; ++i)
	{
		const float aSample = std::clamp(aMix[i], -1.0f, 1.0f);
		theOutput[i] = static_cast<int16_t>(std::lround(aSample * 32767.0f));
	}
}

} // namespace

namespace Sexy
{

SoundManager* CreateSoftwareSoundManager()
{
	return new SoftwareSoundManager(CreatePlatformAudioOutputDevice());
}

MusicInterface* CreateSoftwareMusicInterface(SoundManager*)
{
	return new SoftwareMusicInterface(CreatePlatformAudioOutputDevice());
}

void SetSoftwareAudioPaused(bool thePaused)
{
	std::lock_guard aLock(gAudioDevicesMutex);
	for (AudioOutputDevice* aDevice : gAudioDevices)
		aDevice->Pause(thePaused);
}

} // namespace Sexy
