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
	ok &= check(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "FLATPAK_ID",
	                                       "io.github.example.RemoteClient", true),
	            "synthetic sandbox identity");
	{
		const SDL_Rect rect{ 200, 200, 800, 600 };
		SdlRailWindow window(42, rect);
		window.setStyle(WS_OVERLAPPEDWINDOW, 0);
		window.setVisible(true);
		ok &= check(window.reconcile(nullptr, {}), "app realization");
#ifdef SDL_TEST_WRAP_ICON
		const auto initialAppId = createdAppId;
		ok &= check(initialAppId == "io.github.example.RemoteClient.remoteapp.42",
		            "initial RemoteApp identity survives KWin sandbox validation");
#endif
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
#ifdef SDL_TEST_WRAP_ICON
		SdlRailIcon fallback{ 2, 2, std::vector<uint8_t>(16, 0xAB) };
		SdlRailIcon explicitIcon{ 2, 2, std::vector<uint8_t>(16, 0xCD) };
		window.setFallbackIcon(fallback);
		window.setFallbackIcon(explicitIcon);
		ok &= check(window.reconcile(nullptr, {}), "fallback icon reconciliation");
		ok &= check(iconPixel == 0xABABABAB, "tray fallback preserves first window icon");
		window.setIcon(explicitIcon, true);
		window.setFallbackIcon(fallback);
		ok &= check(window.reconcile(nullptr, {}), "explicit icon reconciliation");
		ok &= check(iconPixel == 0xCDCDCDCD, "explicit window icon overrides fallback");
#endif
		SdlRailWindow identified(45, rect);
		identified.setStyle(WS_OVERLAPPEDWINDOW, 0);
		identified.setVisible(true);
		identified.setAppId("MSTeams");
		ok &= check(identified.reconcile(nullptr, {}), "identified app realization");
#ifdef SDL_TEST_WRAP_ICON
		ok &= check(createdAppId == "io.github.example.RemoteClient.remoteapp.MSTeams",
		            "Windows identity stays inside the sandbox namespace");
#endif
		ok &= check(window.launcherIdentity().first.empty(),
		            "unconfirmed Windows identities cannot become launchers");
		SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ID_NAMESPACE",
		                           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", true);
		identified.setTitle("Synthetic chosen window");
		identified.setAppId("MSTeams");
		const auto scoped = identified.launcherIdentity();
		ok &= check(scoped.first.find(".remoteapp.aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.") !=
		                    std::string::npos &&
		                scoped.second == "Synthetic chosen window",
		            "launcher identity is source-scoped with its selectable title");
		ok &= check(identified.reconcile(nullptr, {}), "scoped window reconciliation");
#ifdef SDL_TEST_WRAP_ICON
		SdlRailWindow recreated(49, rect);
		recreated.setStyle(WS_OVERLAPPEDWINDOW, 0);
		recreated.setVisible(true);
		recreated.setAppId("MSTeams");
		ok &= check(recreated.reconcile(nullptr, {}), "reconnected scoped app realization");
		ok &= check(createdAppId == scoped.first, "native window matches desktop launcher ID");
#endif
		SdlRailWindow sameApp(47, rect);
		sameApp.setStyle(WS_OVERLAPPEDWINDOW, 0);
		sameApp.setAppId("MSTeams");
		ok &= check(sameApp.launcherIdentity().first == scoped.first,
		            "recreated windows retain the stable application identity");
		SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ID_NAMESPACE",
		                           "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", true);
		sameApp.setAppId("MSTeams");
		ok &= check(sameApp.launcherIdentity().first != scoped.first,
		            "the same application from another source cannot share its launcher");
		sameApp.markDeleted();
		ok &= check(sameApp.launcherIdentity().first.empty(), "deleted window is not selectable");
		SdlRailWindow scopedPopup(48, rect);
		scopedPopup.setStyle(WS_POPUP, WS_EX_NOACTIVATE);
		scopedPopup.setAppId("MSTeams");
		ok &= check(scopedPopup.launcherIdentity().first.empty(), "popups are not launch targets");
		SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ID_NAMESPACE");
#ifdef SDL_TEST_WRAP_ICON
		char badgePath[] = "./sdl-rail-badge-XXXXXX";
		const int fd = mkstemp(badgePath);
		ok &= check(fd >= 0, "private badge fixture");
		if (fd < 0)
			return 1;
		close(fd);
		std::vector<Uint8> red(4 * 4 * 4);
		for (size_t i = 0; i < red.size(); i += 4)
		{
			red[i + 2] = 255;
			red[i + 3] = 255;
		}
		auto* badge = SDL_CreateSurfaceFrom(4, 4, SDL_PIXELFORMAT_BGRA32, red.data(), 16);
		ok &= check(badge && SDL_SaveBMP(badge, badgePath), "badge image encoding");
		SDL_DestroySurface(badge);
		ok &= check(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ICON_BADGE",
		                                       badgePath, true),
		            "badge opt-in");
		SdlRailIcon original{ 32, 32, std::vector<uint8_t>(32 * 32 * 4, 0xCC) };
		window.setIcon(original, true);
		ok &= check(window.reconcile(nullptr, {}), "badged icon reconciliation");
		ok &= check(iconPixel == 0xCCCCCCCC && badgeRed == 255 && badgeGreen == 0 && badgeBlue == 0,
		            "badge overlays one corner without replacing the app icon");
		ok &= check(std::all_of(original.bgra.begin(), original.bgra.end(),
		                        [](uint8_t value) { return value == 0xCC; }),
		            "badging does not mutate shared server icon pixels");
		ok &= check(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ICON_BADGE",
		                                       "/nonexistent-freerdp-badge.bmp", true),
		            "missing badge fixture");
		window.setIcon(original, true);
		ok &= check(window.reconcile(nullptr, {}) && badgeRed == 0xCC && badgeGreen == 0xCC &&
		                badgeBlue == 0xCC,
		            "missing badge preserves the unmodified app icon");
		SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), "AVD_REMOTEAPP_ICON_BADGE");
		unlink(badgePath);
		if (const auto* path =
		        SDL_GetEnvironmentVariable(SDL_GetEnvironment(), "AVD_TEST_REMOTEAPP_BADGE"))
		{
			badge = SDL_LoadBMP(path);
			Uint8 r = 0, g = 0, b = 0, a = 255;
			ok &= check(badge && badge->w == 64 && badge->h == 64 &&
			                SDL_ReadSurfacePixel(badge, 0, 0, &r, &g, &b, &a) && a == 0,
			            "packaged launcher badge decodes with transparent corners");
			SDL_DestroySurface(badge);
		}
#endif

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
		SdlRailWindow menu(43, menuRect);
		menu.setStyle(WS_POPUP, WS_EX_NOACTIVATE);
		menu.setVisible(true);
		std::vector<uint32_t> pixels(200 * 100, 0xFF112233);
		menu.updateGfxSurface(pixels.data(), 200 * 4, 200, 100, nullptr, 0, PIXEL_FORMAT_BGRA32);
		ok &= check(!menu.reconcile(nullptr, {}), "parentless menu deferred");
		menu.allowUnparentedPopup();
		ok &= check(menu.reconcile(nullptr, {}), "standalone menu realization");
		ok &= check(menu.window() != nullptr, "standalone menu window");
		if (menu.window())
		{
			ok &= check(SDL_GetWindowParent(menu.window()) == nullptr, "standalone menu parent");
			ok &=
			    check((SDL_GetWindowFlags(menu.window()) & SDL_WINDOW_HIDDEN) != 0, "hidden menu");
			ok &= check((SDL_GetWindowFlags(menu.window()) & SDL_WINDOW_NOT_FOCUSABLE) == 0,
			            "menu keyboard focus");
		}
		SDL_Rect bounds{};
		ok &= check(SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &bounds), "tray output");
		const auto* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
		if (!mode)
			return 1;
		const int nativeWidth = static_cast<int>(std::lround(mode->w * mode->pixel_density));
		const int nativeHeight = static_cast<int>(std::lround(mode->h * mode->pixel_density));
		const SDL_Point nativePoint{ bounds.x + nativeWidth - 30, bounds.y + nativeHeight - 30 };
		ok &= check(
		    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XDG_CURRENT_DESKTOP", "KDE", true) &&
		        SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "HOST_XDG_CONFIG_HOME",
				                           "/nonexistent-freerdp-test", true),
		    "synthetic Plasma tray policy");
		const auto trayPoint = sdl_wayland_tray_point(nativePoint);
		ok &=
		    check(trayPoint.x == bounds.x + static_cast<int>(std::lround(
		                                        (nativeWidth - 30) * static_cast<double>(bounds.w) /
		                                        nativeWidth)) &&
			          trayPoint.y == bounds.y + static_cast<int>(std::lround(
		                                            (nativeHeight - 30) *
		                                            static_cast<double>(bounds.h) / nativeHeight)),
			      "Plasma native-pixel tray point becomes Wayland logical coordinates");
		ok &= check(
		    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "XDG_CURRENT_DESKTOP", "GNOME", true),
		    "synthetic non-Plasma tray policy");
		const auto unchangedPoint = sdl_wayland_tray_point(nativePoint);
		ok &= check(unchangedPoint.x == nativePoint.x && unchangedPoint.y == nativePoint.y,
		            "other tray hosts retain their coordinate convention");
		menu.allowUnparentedPopup(SDL_Point{ bounds.x + bounds.w - 1, bounds.y + bounds.h - 1 });
		ok &= check(menu.reconcile(nullptr, {}), "anchored menu realization");
		ok &= check(menu.window() != nullptr, "anchored menu window");
		ok &= check(SDL_GetPointerProperty(SDL_GetWindowProperties(menu.window()),
		                                   SDL_PROP_WINDOW_WAYLAND_XDG_SURFACE_POINTER,
		                                   nullptr) == nullptr,
		            "renderer preserves custom Wayland surface role");
#ifdef SDL_TEST_WRAP_ICON
		ok &= check(menu.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}, nullptr, {}),
		            "anchored menu first frame");
		SDL_PumpEvents();
		ok &= check((SDL_GetWindowFlags(menu.window()) & SDL_WINDOW_HIDDEN) == 0,
		            "anchored menu shown after first frame");
#endif
		const auto anchor = menu.trayPopupPoint();
		int menuWidth = 0, menuHeight = 0;
		ok &= check(SDL_GetWindowSize(menu.window(), &menuWidth, &menuHeight), "menu logical size");
		ok &= check(anchor && anchor->x == bounds.x + bounds.w - menuWidth &&
		                anchor->y == bounds.y + bounds.h - menuHeight,
		            "tray menu clamped at output edges");
		const SDL_Rect childRect{ menuRect.x + menuRect.w - 6, menuRect.y + 22, 160, 169 };
		SdlRailWindow submenu(47, childRect);
		submenu.setStyle(WS_POPUP, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
		submenu.setVisible(true);
		ok &= check(menu.canAnchorTrayPopup(submenu), "ownerless submenu follows tray parent");
		ok &= check(!window.canAnchorTrayPopup(submenu), "ordinary app is not a tray anchor");
		/* Upstream normalizes quantized pixel sizes to the output scale. */
		const float menuDensity = SDL_GetWindowDisplayScale(menu.window());
		const int childWidth = static_cast<int>(std::lround(childRect.w / menuDensity));
		const int childHeight = static_cast<int>(std::lround(childRect.h / menuDensity));
		const auto childAnchor = menu.trayPopupChildPoint(childRect);
		ok &= check(anchor && childAnchor && childAnchor->x + childWidth == anchor->x &&
		                childAnchor->y == bounds.y + bounds.h - childHeight,
		            "submenu flips left and stays on parent output at bottom-right edge");
		submenu.allowUnparentedPopup(childAnchor);
		std::vector<uint32_t> childPixels(childRect.w * childRect.h, 0xFF112233);
		submenu.updateGfxSurface(childPixels.data(), childRect.w * 4, childRect.w, childRect.h,
		                         nullptr, 0, PIXEL_FORMAT_BGRA32);
		ok &= check(submenu.reconcile(nullptr, {}), "relocated submenu realization");
		const auto actualChildAnchor = submenu.trayPopupPoint();
		ok &= check(actualChildAnchor && childAnchor && actualChildAnchor->x == childAnchor->x &&
		                actualChildAnchor->y == childAnchor->y,
		            "submenu layer preserves translated anchor");
		const auto childServerRect = submenu.serverRect(submenu.outerRect());
		ok &= check(SDL_RectsEqual(&childRect, &childServerRect),
		            "submenu relocation preserves server input coordinates");
		ok &=
		    check(!submenu.canAnchorTrayPopup(menu), "tray root cannot become its child's submenu");
		submenu.setVisible(false);
		std::ignore = submenu.reconcile(nullptr, {});
		const auto menuServerRect = menu.serverRect(menu.outerRect());
		ok &= check(SDL_RectsEqual(&menuRect, &menuServerRect),
		            "tray placement preserves server input origin");
		menu.setVisible(false);
		ok &= check(!menu.reconcile(nullptr, {}), "tray hide");
		ok &= check(menu.window() == nullptr, "tray surface released on hide");
		menu.setVisible(true);
		menu.updateGfxSurface(pixels.data(), 200 * 4, 200, 100, nullptr, 0, PIXEL_FORMAT_BGRA32);
		menu.allowUnparentedPopup(SDL_Point{ bounds.x + 10, bounds.y + 10 });
		ok &= check(menu.reconcile(nullptr, {}), "tray surface recreated");
#ifdef SDL_TEST_WRAP_ICON
		ok &= check(menu.paint(nullptr, SDL_PIXELFORMAT_BGRA32, {}, nullptr, {}),
		            "reopened tray first frame");
#endif
		const auto newAnchor = menu.trayPopupPoint();
		ok &= check(newAnchor && newAnchor->x == bounds.x + 10 && newAnchor->y == bounds.y + 10,
		            "reopened tray menu uses new click position");
		const SDL_Rect leftChildRect{ menuRect.x - 154, menuRect.y + 22, 160, 169 };
		SdlRailWindow leftSubmenu(48, leftChildRect);
		leftSubmenu.setStyle(WS_POPUP, WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
		ok &= check(menu.canAnchorTrayPopup(leftSubmenu), "left-opening submenu finds tray parent");
		const auto leftChildAnchor = menu.trayPopupChildPoint(leftChildRect);
		ok &= check(SDL_GetWindowSize(menu.window(), &menuWidth, &menuHeight),
		            "reopened tray menu logical size");
		ok &=
		    check(leftChildAnchor && newAnchor && leftChildAnchor->x == newAnchor->x + menuWidth &&
			          leftChildAnchor->y ==
			              newAnchor->y + static_cast<int>(std::lround(22 / menuDensity)),
			      "submenu flips right at left output edge and retains row alignment");
		int count = 0;
		auto* displays = SDL_GetDisplays(&count);
		for (int n = 0; n < count; n++)
		{
			SDL_Rect output{};
			ok &= check(SDL_GetDisplayBounds(displays[n], &output), "tray target output bounds");
			SdlRailWindow otherMenu(44 + n, menuRect);
			otherMenu.setStyle(WS_POPUP, WS_EX_NOACTIVATE);
			otherMenu.setVisible(true);
			otherMenu.updateGfxSurface(pixels.data(), 200 * 4, 200, 100, nullptr, 0,
			                           PIXEL_FORMAT_BGRA32);
			otherMenu.allowUnparentedPopup(SDL_Point{ output.x + 10, output.y + 10 });
			ok &= check(otherMenu.reconcile(nullptr, {}), "tray realization on each output");
		}
		SDL_free(displays);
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
	sdl_wayland_cleanup();
	SDL_Quit();
	if (!ok)
		std::cerr << "Wayland resize band or background tray menu regression\n";
	return ok ? 0 : 1;
}
