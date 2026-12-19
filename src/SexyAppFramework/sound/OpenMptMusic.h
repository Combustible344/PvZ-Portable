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

#ifndef PVZP_SEXYAPPFRAMEWORK_SOUND_OPENMPTMUSIC_H
#define PVZP_SEXYAPPFRAMEWORK_SOUND_OPENMPTMUSIC_H

#include <libopenmpt/libopenmpt.h>
#include <libopenmpt/libopenmpt_ext.h>

namespace Sexy
{

class OpenMptMusic
{
public:
	OpenMptMusic() = default;
	~OpenMptMusic();
	OpenMptMusic(const OpenMptMusic&) = delete;
	OpenMptMusic& operator=(const OpenMptMusic&) = delete;

	bool Load(const void* theData, size_t theSize, int theSampleRate);

	// Rendering is pulled by the platform audio device on its audio thread.
	// The output is interleaved stereo float at the sample rate passed to Load.
	size_t Render(float* theOutput, size_t theFrames);

	void Rewind(int thePackedOrder);
	void SetLooping(bool theLooping);
	void JumpToOrder(int thePackedOrder);
	int GetOrder() const;
	void SetChannelVolume(int theChannel, double theVolume);

private:
	openmpt_module_ext* mModuleExt = nullptr;
	openmpt_module* mModule = nullptr;
	openmpt_module_ext_interface_interactive mInteractive = {};
	int mSampleRate = 44100;
};

}

#endif // PVZP_SEXYAPPFRAMEWORK_SOUND_OPENMPTMUSIC_H
