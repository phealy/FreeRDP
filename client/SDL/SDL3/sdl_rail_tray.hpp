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
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include <SDL3/SDL_rect.h>

struct SdlRailIcon;

class SdlRailTray
{
  public:
	using Key = std::pair<uint32_t, uint32_t>;
	using Notify = std::function<void(Key, uint32_t, const SDL_Point&, const std::string&)>;
	explicit SdlRailTray(Notify notify);
	~SdlRailTray();
	SdlRailTray(const SdlRailTray&) = delete;
	SdlRailTray& operator=(const SdlRailTray&) = delete;

	/* Window orders arrive on the RDP thread; D-Bus work runs only in process(). */
	void update(Key key, bool fresh, const char* title, const SdlRailIcon* icon,
	            const uint32_t* version, const bool* hidden);
	void remove(Key key);
	void clear();
	void process();

  private:
	struct Impl;
	std::unique_ptr<Impl> _impl;
};
