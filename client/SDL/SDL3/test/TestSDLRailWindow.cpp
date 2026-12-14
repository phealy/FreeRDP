/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * Copyright 2026 FreeRDP contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "../sdl_rail_window.hpp"
#include "../sdl_wayland.hpp"

#include <freerdp/codec/color.h>
#include <freerdp/window.h>
#include <algorithm>
#include <cmath>
#include <iostream>

#ifdef SDL_TEST_WRAP_ICON
#include <unistd.h>
static uint32_t iconPixel = 0;
static Uint8 badgeRed = 0, badgeGreen = 0, badgeBlue = 0;
static std::string createdAppId;
static size_t presents = 0;
extern "C" bool __wrap_SDL_RenderPresent(SDL_Renderer*)
{
	/* Observe commits without displaying a synthetic test image on the user's desktop. */
	presents++;
	return true;
}
extern "C" bool __real_SDL_SetWindowIcon(SDL_Window*, SDL_Surface*);
extern "C" bool __real_SDL_SetHint(const char*, const char*);
extern "C" bool __wrap_SDL_SetHint(const char* name, const char* value)
{
	if (std::string(name) == SDL_HINT_APP_ID && value)
		createdAppId = value;
	return __real_SDL_SetHint(name, value);
}
extern "C" bool __wrap_SDL_SetWindowIcon(SDL_Window* window, SDL_Surface* icon)
{
	iconPixel = *static_cast<const uint32_t*>(icon->pixels);
	Uint8 alpha = 0;
	std::ignore = SDL_ReadSurfacePixel(icon, icon->w * 3 / 4, icon->h * 3 / 4, &badgeRed,
	                                   &badgeGreen, &badgeBlue, &alpha);
	return __real_SDL_SetWindowIcon(window, icon);
}
#endif

static bool check(bool result, const char* name)
{
	if (!result)
		std::cerr << name << " failed: " << SDL_GetError() << "\n";
	return result;
}

int main()
{
	if (!SDL_Init(SDL_INIT_VIDEO) || std::string(SDL_GetCurrentVideoDriver()) != "wayland")
		return 77;
	bool ok = true;
	{
		const SDL_Rect rect{ 200, 200, 800, 600 };
		SdlRailWindow window(42, rect);
		window.setStyle(WS_OVERLAPPEDWINDOW, 0);
		window.setVisible(true);
		ok &= check(window.reconcile(nullptr, {}), "app realization");
		if (!window.window())
			return 1;
		if (!sdl_wayland_has_border_insets())
		{
			const SDL_Rect empty{};
			const auto insets = window.insets();
			ok &= check(SDL_RectsEqual(&insets, &empty),
			            "no custom resize band without native inset support");
		}
		const auto roundtrip = window.serverRect(window.outerRect());
		ok &= check(SDL_RectsEqual(&rect, &roundtrip), "content geometry roundtrip");
		ok &= check((SDL_GetWindowFlags(window.window()) & SDL_WINDOW_HIDDEN) != 0, "hidden app");
		const SDL_Rect menuRect{ 300, 300, 200, 100 };
		SdlRailWindow remapped(46, menuRect);
		remapped.setStyle(WS_POPUP, WS_EX_NOACTIVATE);
		ok &= check(remapped.takeSurfaceChange(0), "first mapping accepts valid surface ID zero");
		std::vector<uint32_t> remapPixels(200 * 100, 0xFF112233);
		remapped.updateGfxSurface(remapPixels.data(), 200 * 4, 200, 100, nullptr, 0,
		                          PIXEL_FORMAT_BGRA32);
		ok &= check(!remapped.takeSurfaceChange(0), "undamaged mapped frame is retained");
		remapped.setVisible(false);
		std::ignore = remapped.reconcile(nullptr, {});
		ok &= check(!remapped.takeSurfaceChange(0), "hidden popup ignores undamaged frames");
		remapped.setVisible(true);
		ok &= check(remapped.takeSurfaceChange(0), "restored popup reloads the same GFX surface");
#ifdef SDL_TEST_WRAP_ICON
		SdlRailWindow restored(46, rect);
		restored.setStyle(WS_OVERLAPPEDWINDOW, 0);
		restored.setVisible(true);
		std::vector<uint32_t> frame(800 * 600, 0xFF112233);
		restored.updateGfxSurface(frame.data(), 800 * 4, 800, 600, nullptr, 0, PIXEL_FORMAT_BGRA32);
		ok &= check(restored.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}, nullptr, {}),
		            "initial cached app frame");
		const auto firstPresents = presents;
		restored.setVisible(false);
		ok &= check(!restored.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}, nullptr, {}),
		            "app hides to tray");
		restored.setVisible(true);
		ok &= check(restored.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}, nullptr, {}),
		            "app restores from tray");
		ok &= check(presents > firstPresents,
		            "restore presents cached content without server damage");
#endif
	}
	SDL_Quit();
	if (!ok)
		std::cerr << "Wayland resize band or background tray menu regression\n";
	return ok ? 0 : 1;
}
