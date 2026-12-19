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

#ifndef PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERBOOTSTRAP_H
#define PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERBOOTSTRAP_H

namespace Sexy
{

class SexyAppBase;

/*
 * Desktop/window-system integration point for creating a rendering surface.
 *
 * This is the only non-backend module allowed to know that candidate graphics
 * APIs need different window flags/context creation. The platform Window and
 * game code call this generic entry point and only see the initialized
 * SexyAppBase::mRenderInterface afterward.
 */
bool InitializeRenderPlatform(SexyAppBase* theApp);

}

#endif // PVZP_SEXYAPPFRAMEWORK_GRAPHICS_RENDERBOOTSTRAP_H
