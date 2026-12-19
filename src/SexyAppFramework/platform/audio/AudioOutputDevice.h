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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_AUDIO_AUDIOOUTPUTDEVICE_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_AUDIO_AUDIOOUTPUTDEVICE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace Sexy
{

// PCM sink used by the shared software mixer. A platform implementation pulls
// 16-bit stereo samples through the callback; all game-facing SoundManager and
// MusicInterface behavior stays in SoftwareAudio.cpp.
class AudioOutputDevice
{
public:
	using RenderCallback = std::function<void(int16_t*, size_t)>;

	virtual ~AudioOutputDevice() = default;

	virtual bool Start(RenderCallback theCallback) = 0;
	virtual void Stop() = 0;
	virtual void Pause(bool thePaused) = 0;
	virtual bool IsOpen() const = 0;
};

// Implemented by Win32Audio.cpp / AndroidAudio.cpp for the active target.
std::unique_ptr<AudioOutputDevice> CreatePlatformAudioOutputDevice();

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_AUDIO_AUDIOOUTPUTDEVICE_H
