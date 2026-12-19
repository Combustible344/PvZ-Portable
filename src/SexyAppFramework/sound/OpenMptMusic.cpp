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

#include "OpenMptMusic.h"
#include "misc/Log.h"

using namespace Sexy;

OpenMptMusic::~OpenMptMusic()
{
	if (mModuleExt != nullptr)
		openmpt_module_ext_destroy(mModuleExt);
}

bool OpenMptMusic::Load(const void* theData, size_t theSize, int theSampleRate)
{
	if (theData == nullptr || theSize == 0)
		return false;

	int aError = 0;
	const char* aErrorMessage = nullptr;
	mModuleExt = openmpt_module_ext_create_from_memory(
		theData, theSize, nullptr, nullptr, nullptr, nullptr, &aError, &aErrorMessage, nullptr);
	if (mModuleExt == nullptr)
	{
		LogInfoLn("Failed to load MOD music: {}", aErrorMessage != nullptr ? aErrorMessage : "unknown error");
		return false;
	}

	mModule = openmpt_module_ext_get_module(mModuleExt);
	if (mModule == nullptr || !openmpt_module_ext_get_interface(
		mModuleExt, LIBOPENMPT_EXT_C_INTERFACE_INTERACTIVE, &mInteractive, sizeof(mInteractive)))
	{
		return false;
	}

	mSampleRate = theSampleRate;
	openmpt_module_set_repeat_count(mModule, -1);
	openmpt_module_ctl_set_boolean(mModule, "seek.sync_samples", 0);
	return true;
}

size_t OpenMptMusic::Render(float* theOutput, size_t theFrames)
{
	if (mModule == nullptr || theOutput == nullptr || theFrames == 0)
		return 0;
	return openmpt_module_read_interleaved_float_stereo(mModule, mSampleRate, theFrames, theOutput);
}

void OpenMptMusic::Rewind(int thePackedOrder)
{
	openmpt_module_set_position_seconds(mModule, 0.0);
	if (thePackedOrder > 0)
		JumpToOrder(thePackedOrder);
}

void OpenMptMusic::SetLooping(bool theLooping)
{
	openmpt_module_set_repeat_count(mModule, theLooping ? -1 : 0);
}

void OpenMptMusic::JumpToOrder(int thePackedOrder)
{
	const auto aValue = static_cast<uint32_t>(thePackedOrder);
	openmpt_module_set_position_order_row(
		mModule,
		static_cast<int32_t>(aValue & 0xFFFF),
		static_cast<int32_t>((aValue >> 16) & 0xFFFF));
}

int OpenMptMusic::GetOrder() const
{
	const uint32_t aOrder = static_cast<uint32_t>(openmpt_module_get_current_order(mModule));
	const uint32_t aRow = static_cast<uint32_t>(openmpt_module_get_current_row(mModule));
	return static_cast<int>((aRow << 16) | (aOrder & 0xFFFF));
}

void OpenMptMusic::SetChannelVolume(int theChannel, double theVolume)
{
	mInteractive.set_channel_volume(mModuleExt, theChannel, theVolume);
}
