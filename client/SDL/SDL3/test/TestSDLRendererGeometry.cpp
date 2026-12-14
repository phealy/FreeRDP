/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * SDL mapped-renderer clipping tests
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

#include "../sdl_renderer_geometry.hpp"

#include <cstdio>

static bool expect(bool value, const char* message)
{
	if (!value)
		(void)fprintf(stderr, "FAIL: %s\n", message);
	return value;
}

int main()
{
	using sdl_renderer_geometry::placement;
	MAPPED_GEOMETRY geometry{};
	geometry.topLevelId = 42;
	geometry.topLevelLeft = -200;
	geometry.topLevelTop = 100;
	geometry.left = 10;
	geometry.top = 20;
	geometry.right = 110;
	geometry.bottom = 100;
	bool rc = expect(!placement(geometry).visible,
	                 "an empty visible region must not display an unclipped video");

	RDP_RECT full{ 0, 0, 100, 80 };
	geometry.geometry.rects = &full;
	geometry.geometry.nRectCount = 1;
	auto p = placement(geometry);
	rc &= expect(p.windowId == 42 && p.origin.x == -200 && p.origin.y == 100,
	             "mapped video retains its RemoteApp owner and coordinate origin");
	rc &= expect(p.visible && p.region.size() == 1, "a full visible region displays the video");
	rc &= expect(p.rect.x == -190 && p.rect.y == 120,
	             "tracked coordinates are relative to the top-level window");

	RDP_RECT outside{ 200, 200, 10, 10 };
	geometry.geometry.rects = &outside;
	rc &= expect(!placement(geometry).visible,
	             "regions outside the tracked rectangle must not display an unclipped video");

	RDP_RECT partial{ -10, -20, 60, 50 };
	geometry.geometry.rects = &partial;
	p = placement(geometry);
	rc &= expect(p.visible && p.region.size() == 1, "an intersecting region remains visible");
	if (p.region.size() == 1)
		rc &= expect(p.region.front().x == -190 && p.region.front().y == 120 &&
		                 p.region.front().w == 50 && p.region.front().h == 30,
		             "partial regions are intersected with the tracked rectangle");

	RDP_RECT degenerate{ 20, 20, 0, 20 };
	geometry.geometry.rects = &degenerate;
	rc &= expect(!placement(geometry).visible, "a zero-area region must not display the video");

	RDP_RECT overlapping[]{ { 0, 0, 60, 80 }, { 0, 0, 60, 80 } };
	geometry.geometry.rects = overlapping;
	geometry.geometry.nRectCount = 2;
	p = placement(geometry);
	rc &= expect(p.visible && p.region.size() == 2,
	             "overlapping partial regions do not imply that the whole video is visible");
	if (p.region.size() == 2)
		rc &= expect(p.region.front().x == -190 && p.region.front().w == 60,
		             "partial clipping preserves the covered part of the video");

	return rc ? 0 : 1;
}
