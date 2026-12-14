/**
 * FreeRDP: A Remote Desktop Protocol Implementation
 * SDL wrapped-text rendering tests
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

#include "../dialogs/sdl_widget.hpp"

#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

static SDL_Rect textBounds(std::shared_ptr<SDL_Renderer>& renderer, SDL_Surface* surface,
                           float width)
{
	if (!SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255) || !SDL_RenderClear(renderer.get()))
		return {};
	SdlWidget widget(renderer, SDL_FRect{ 0, 0, width, 120 });
	if (!widget.set_wrap(true, 300) || !widget.update_text("MMMM MMMM") ||
	    !SDL_FlushRenderer(renderer.get()))
		return {};
	int left = surface->w, top = surface->h, right = -1, bottom = -1;
	int lines = 0;
	for (int y = 0; y < surface->h; y++)
	{
		const auto row = static_cast<const Uint8*>(surface->pixels) + y * surface->pitch;
		for (int x = 0; x < surface->w; x++)
		{
			if (row[x * 4] > 160 && row[x * 4 + 1] > 160 && row[x * 4 + 2] > 160)
			{
				if (bottom < 0 || y > bottom + 1)
					lines++;
				left = std::min(left, x);
				top = std::min(top, y);
				right = std::max(right, x);
				bottom = std::max(bottom, y);
			}
		}
	}
	if (lines != 2)
	{
		(void)fprintf(stderr, "Expected two lines of text, got %d\n", lines);
		return {};
	}
	return SDL_Rect{ left, top, right - left + 1, bottom - top + 1 };
}

int main()
{
	if (!SDL_Init(SDL_INIT_VIDEO) || !TTF_Init())
		return 1;
	bool rc = false;
	{
		const auto surface = std::shared_ptr<SDL_Surface>(
		    SDL_CreateSurface(600, 160, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
		auto renderer = std::shared_ptr<SDL_Renderer>(
		    surface ? SDL_CreateSoftwareRenderer(surface.get()) : nullptr, SDL_DestroyRenderer);
		if (renderer)
		{
			const auto wide = textBounds(renderer, surface.get(), 500);
			const auto narrow = textBounds(renderer, surface.get(), 150);
			if (wide.h > 0 && narrow.h > 0)
			{
				const auto a = static_cast<float>(wide.w) / wide.h;
				const auto b = static_cast<float>(narrow.w) / narrow.h;
				rc = std::fabs(a - b) < 0.05f * std::max(a, b) && wide.x + wide.w <= 500 &&
				     wide.y + wide.h <= 120 && narrow.x + narrow.w <= 150 &&
				     narrow.y + narrow.h <= 120;
			}
			if (!rc)
				(void)fprintf(stderr, "Text was stretched or clipped: wide=%dx%d narrow=%dx%d\n",
				              wide.w, wide.h, narrow.w, narrow.h);
		}
	}
	TTF_Quit();
	SDL_Quit();
	return rc ? 0 : 1;
}
