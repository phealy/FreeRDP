/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * SDL mapped-renderer geometry
 *
 * Copyright 2026 FreeRDP contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef FREERDP_CLIENT_SDL_RENDERER_GEOMETRY_HPP
#define FREERDP_CLIENT_SDL_RENDERER_GEOMETRY_HPP

#include <algorithm>
#include <vector>

#include <SDL3/SDL_rect.h>
#include <freerdp/client/geometry.h>

namespace sdl_renderer_geometry
{
	struct Placement
	{
		bool visible = false;
		uint64_t windowId = 0;
		SDL_Point origin{};
		SDL_Rect rect{};
		std::vector<SDL_Rect> region;
	};

	inline Placement placement(const MAPPED_GEOMETRY& geometry)
	{
		Placement p;
		p.windowId = geometry.topLevelId;
		p.origin = { geometry.topLevelLeft, geometry.topLevelTop };
		p.rect = { static_cast<int>(geometry.topLevelLeft + geometry.left),
			       static_cast<int>(geometry.topLevelTop + geometry.top),
			       static_cast<int>(std::max<INT64>(0, geometry.right - geometry.left)),
			       static_cast<int>(std::max<INT64>(0, geometry.bottom - geometry.top)) };
		for (UINT32 i = 0; geometry.geometry.rects && (i < geometry.geometry.nRectCount); i++)
		{
			const RDP_RECT& r = geometry.geometry.rects[i];
			const int left = std::max(0, static_cast<int>(r.x));
			const int top = std::max(0, static_cast<int>(r.y));
			const int right = std::min(p.rect.w, r.x + r.width);
			const int bottom = std::min(p.rect.h, r.y + r.height);
			if ((right <= left) || (bottom <= top))
				continue;
			p.region.push_back({ p.rect.x + left, p.rect.y + top, right - left, bottom - top });
		}
		// An empty SDL overlay clip means unrestricted rendering, not hidden video.
		p.visible = !p.region.empty();
		return p;
	}
}

#endif
