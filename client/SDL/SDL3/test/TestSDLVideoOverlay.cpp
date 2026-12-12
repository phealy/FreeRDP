#include "../sdl_window.hpp"

#include <array>
#include <cstdio>

static bool pixel(SDL_Renderer* renderer, int x, int y, Uint8 red, Uint8 green, Uint8 blue)
{
	SDL_Surface* image = SDL_RenderReadPixels(renderer, nullptr);
	Uint8 r = 0, g = 0, b = 0, a = 0;
	const bool rc = image && SDL_ReadSurfacePixel(image, x, y, &r, &g, &b, &a) && r == red &&
	                g == green && b == blue;
	if (!rc)
		(void)fprintf(stderr, "pixel (%d,%d) was %u,%u,%u, expected %u,%u,%u\n", x, y, r, g, b, red,
		              green, blue);
	SDL_DestroySurface(image);
	return rc;
}

int main()
{
	if (!SDL_Init(SDL_INIT_VIDEO))
		return 1;
	bool rc = false;
	{
		auto window = SdlWindow::create(SDL_GetPrimaryDisplay(), "Video overlay test",
		                                SDL_WINDOW_HIDDEN, 32, 32);
		std::array<Uint8, 4 * 4 * 4> pixels{};
		for (size_t i = 0; i < pixels.size(); i += 4)
		{
			pixels[i + 1] = 255;
			pixels[i + 3] = i < 4 * 4 ? 0 : 255;
		}
		const SDL_FRect dst{ 0, 0, 32, 32 };
		const std::vector<SDL_FRect> clip{ { 0, 0, 16, 32 } };
		rc = window.renderer() && window.fill(Uint8{ 0 }, 0, 255) &&
		     window.setVideoOverlay(1, pixels.data(), 16, 4, 4, dst, clip, true, true);
		window.updateSurface();
		rc = pixel(window.renderer(), 4, 2, 0, 0, 255) && rc;
		rc = pixel(window.renderer(), 4, 20, 0, 255, 0) && rc;
		rc = pixel(window.renderer(), 24, 20, 0, 0, 255) && rc;
		// GUID_NULL callers keep opaque rendering, even when alpha bytes are zero.
		rc = window.setVideoOverlay(1, nullptr, 16, 4, 4, dst, clip, true, false) && rc;
		window.updateSurface();
		rc = pixel(window.renderer(), 4, 2, 0, 255, 0) && rc;
		rc = pixel(window.renderer(), 24, 20, 0, 0, 255) && rc;
		rc = window.setVideoOverlay(1, nullptr, 16, 4, 4, dst, clip, false, true) && rc;
		window.updateSurface();
		rc = pixel(window.renderer(), 4, 20, 0, 0, 255) && rc;
	}
	SDL_Quit();
	return rc ? 0 : 1;
}
