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

#ifndef PVZP_SEXYAPPFRAMEWORK_PLATFORM_PLATFORM_H
#define PVZP_SEXYAPPFRAMEWORK_PLATFORM_PLATFORM_H

#include <cstdint>
#include <string_view>

#include "platform/PlatformBackend.h"

namespace Sexy
{

PlatformBackend* CreatePlatformBackend(PlatformBackendKind theKind);

// Returns the active backend. InitializePlatform must be called before other
// subsystem code touches platform services.
bool InitializePlatform(PlatformBackendKind theKind = PlatformBackendKind::Auto);
void ShutdownPlatform();
PlatformBackend* GetPlatform();

// Low-level debug-channel sink. Unlike other platform helpers, this may be
// called before InitializePlatform (and from Platform.cpp itself).
void PlatformWriteDebugOutput(std::string_view theText);

// Android uses this to keep the system splash screen visible until the game
// has an actual intro frame to show, instead of revealing the launcher behind
// a not-yet-drawn native window. Other platforms treat it as a no-op.
void PlatformNotifyGameReady();

inline uint32_t PlatformGetTicks()
{
	return static_cast<uint32_t>(GetPlatform()->GetTicksMs());
}

inline int64_t PlatformGetPerformanceCounter()
{
	return GetPlatform()->GetPerformanceCounter();
}

inline int64_t PlatformGetPerformanceFrequency()
{
	return GetPlatform()->GetPerformanceFrequency();
}

inline void PlatformSleepMs(uint32_t theMilliseconds)
{
	GetPlatform()->SleepMs(theMilliseconds);
}

inline void PlatformSleepNs(uint64_t theNanoseconds)
{
	// A zero-length sleep should still yield; round sub-millisecond delays up.
	GetPlatform()->SleepMs(static_cast<uint32_t>((theNanoseconds + 999999ULL) / 1000000ULL));
}

} // namespace Sexy

#endif // PVZP_SEXYAPPFRAMEWORK_PLATFORM_PLATFORM_H
