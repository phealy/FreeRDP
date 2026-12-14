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
#include "sdl_rail_tray.hpp"
#include "sdl_rail_window.hpp"
#include "sdl_types.hpp"
#include "sdl_utils.hpp"

#include <map>
#include <mutex>
#include <string>

#ifdef WITH_SDL_GIO_TRAY
#include <gio/gio.h>
#endif

struct SdlRailTray::Impl
{
	struct State
	{
		std::string title = "RemoteApp";
		SdlRailIcon icon;
		uint32_t version = 0;
		bool hidden = false;
		uint64_t incarnation = 0;
	};
	Notify notify;
	std::mutex mutex;
	std::map<Key, State> wanted;
	bool dirty = false;
	uint64_t nextIncarnation = 0;
#ifdef WITH_SDL_GIO_TRAY
	struct Item
	{
		Impl* owner = nullptr;
		Key key{};
		State state;
		std::string path;
		guint registration = 0;
		bool active = true;
		GDBusConnection* connection = nullptr;
		std::string activationToken;
		~Item()
		{
			if (connection)
			{
				if (!g_dbus_connection_is_closed(connection))
					g_dbus_connection_close_sync(connection, nullptr, nullptr);
				g_object_unref(connection);
			}
		}
	};
	GMainContext* context = g_main_context_new();
	GDBusConnection* connection = nullptr;
	GDBusNodeInfo* node = nullptr;
	guint watcher = 0;
	SDL_TimerID timer = 0;
	bool tried = false;
	bool host = false;
	std::map<Key, std::shared_ptr<Item>> items;

	static Uint32 SDLCALL tick(void*, SDL_TimerID, Uint32 interval)
	{
		(void)sdl_push_user_event(SDL_EVENT_USER_UPDATE);
		return interval;
	}

	void registerItem(const Item& item)
	{
		g_dbus_connection_call(item.connection, "org.kde.StatusNotifierWatcher",
		                       "/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher",
		                       "RegisterStatusNotifierItem",
		                       g_variant_new("(s)", item.path.c_str()), nullptr,
		                       G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, nullptr, nullptr);
	}

	static void appeared(GDBusConnection*, const gchar*, const gchar*, gpointer data)
	{
		auto& self = *static_cast<Impl*>(data);
		self.host = true;
		for (const auto& entry : self.items)
			self.registerItem(*entry.second);
	}

	static void vanished(GDBusConnection*, const gchar*, gpointer data)
	{
		static_cast<Impl*>(data)->host = false;
	}

	static GVariant* pixmap(const State& state)
	{
		GVariantBuilder builder;
		g_variant_builder_init(&builder, G_VARIANT_TYPE("a(iiay)"));
		const auto& icon = state.icon;
		if (icon.w && icon.h && icon.bgra.size() == 4ULL * icon.w * icon.h)
		{
			std::vector<uint8_t> argb(icon.bgra.size());
			for (size_t i = 0; i < argb.size(); i += 4)
			{
				argb[i] = icon.bgra[i + 3];
				argb[i + 1] = icon.bgra[i + 2];
				argb[i + 2] = icon.bgra[i + 1];
				argb[i + 3] = icon.bgra[i];
			}
			g_variant_builder_add(
			    &builder, "(ii@ay)", static_cast<gint>(icon.w), static_cast<gint>(icon.h),
			    g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, argb.data(), argb.size(), 1));
		}
		return g_variant_builder_end(&builder);
	}

	static GVariant* property(GDBusConnection*, const gchar*, const gchar*, const gchar*,
	                          const gchar* name, GError**, gpointer data)
	{
		const auto& item = **static_cast<std::shared_ptr<Item>*>(data);
		const auto& state = item.state;
		const std::string prop = name;
		if (prop == "Category")
			return g_variant_new_string("ApplicationStatus");
		if (prop == "Id")
			return g_variant_new_string(item.path.c_str());
		if (prop == "Title")
			return g_variant_new_string(state.title.c_str());
		if (prop == "Status")
			return g_variant_new_string(state.hidden ? "Passive" : "Active");
		if (prop == "WindowId")
			return g_variant_new_int32(0);
		if (prop == "IconName")
			return g_variant_new_string(state.icon.bgra.empty() ? "application-x-executable" : "");
		if (prop == "IconPixmap")
			return pixmap(state);
		if (prop == "ToolTip")
			return g_variant_new("(s@a(iiay)ss)", "", pixmap(state), state.title.c_str(), "");
		if (prop == "ItemIsMenu")
			return g_variant_new_boolean(FALSE);
		return nullptr;
	}

	static void method(GDBusConnection*, const gchar*, const gchar*, const gchar*,
	                   const gchar* name, GVariant* parameters, GDBusMethodInvocation* invocation,
	                   gpointer data)
	{
		auto& item = **static_cast<std::shared_ptr<Item>*>(data);
		if (!item.active)
		{
			g_dbus_method_invocation_return_dbus_error(
			    invocation, "org.freedesktop.DBus.Error.UnknownObject", "Icon was removed");
			return;
		}
		const std::string methodName = name;
		if (methodName == "ProvideXdgActivationToken")
		{
			const gchar* token = nullptr;
			g_variant_get(parameters, "(&s)", &token);
			item.activationToken = token;
			g_dbus_method_invocation_return_value(invocation, nullptr);
			return;
		}
		if (methodName == "Scroll")
		{
			g_dbus_method_invocation_return_value(invocation, nullptr);
			return;
		}
		SDL_Point point{};
		g_variant_get(parameters, "(ii)", &point.x, &point.y);
		const std::string token = std::exchange(item.activationToken, {});
		const uint32_t methodCode = methodName == "Activate"            ? 1
		                            : methodName == "ContextMenu"       ? 2
		                            : methodName == "SecondaryActivate" ? 3
		                                                                : 0;
		WLog_INFO(CLIENT_TAG("sdl.remoteapp.diag"),
		          "RDIAG tray_method id=%" PRIu32 " icon=%" PRIu32 " method=%" PRIu32
		          " version=%" PRIu32 " x=%d y=%d token=%d",
		          item.key.first, item.key.second, methodCode, item.state.version, point.x, point.y,
		          !token.empty());
		auto& notify = item.owner->notify;
		const auto send = [&](uint32_t message) { notify(item.key, message, point, token); };
		if (methodName == "Activate")
		{
			if (item.state.version >= 4)
				send(0x400); /* NIN_SELECT */
			else
			{
				send(0x201); /* WM_LBUTTONDOWN */
				send(0x202); /* WM_LBUTTONUP */
			}
		}
		else if (methodName == "ContextMenu")
		{
			if (item.state.version >= 4)
				send(0x7B); /* WM_CONTEXTMENU */
			else
			{
				send(0x204); /* WM_RBUTTONDOWN */
				send(0x205); /* WM_RBUTTONUP */
			}
		}
		else if (methodName == "SecondaryActivate")
			send(0x203); /* WM_LBUTTONDBLCLK */
		g_dbus_method_invocation_return_value(invocation, nullptr);
	}

	static GDBusConnection* connect()
	{
		char* address = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
		if (!address)
			return nullptr;
		auto* connection = g_dbus_connection_new_for_address_sync(
		    address,
		    static_cast<GDBusConnectionFlags>(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
			                                  G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
		    nullptr, nullptr, nullptr);
		g_free(address);
		if (connection)
			g_dbus_connection_set_exit_on_close(connection, FALSE);
		return connection;
	}

	bool init()
	{
		if (tried)
			return connection != nullptr;
		tried = true;
		connection = connect();
		if (!connection)
			return false;
		static const char xml[] =
		    "<node><interface name='org.kde.StatusNotifierItem'>"
		    "<property name='Category' type='s' access='read'/>"
		    "<property name='Id' type='s' access='read'/>"
		    "<property name='Title' type='s' access='read'/>"
		    "<property name='Status' type='s' access='read'/>"
		    "<property name='WindowId' type='i' access='read'/>"
		    "<property name='IconName' type='s' access='read'/>"
		    "<property name='IconPixmap' type='a(iiay)' access='read'/>"
		    "<property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
		    "<property name='ItemIsMenu' type='b' access='read'/>"
		    "<method name='ProvideXdgActivationToken'><arg type='s' direction='in'/></method>"
		    "<method name='Activate'><arg type='i' direction='in'/>"
		    "<arg type='i' direction='in'/></method>"
		    "<method name='ContextMenu'><arg type='i' direction='in'/>"
		    "<arg type='i' direction='in'/></method>"
		    "<method name='SecondaryActivate'><arg type='i' direction='in'/>"
		    "<arg type='i' direction='in'/></method>"
		    "<method name='Scroll'><arg type='i' direction='in'/>"
		    "<arg type='s' direction='in'/></method>"
		    "<signal name='NewIcon'/><signal name='NewToolTip'/><signal name='NewTitle'/>"
		    "<signal name='NewStatus'><arg type='s'/></signal>"
		    "</interface></node>";
		node = g_dbus_node_info_new_for_xml(xml, nullptr);
		watcher = g_bus_watch_name_on_connection(connection, "org.kde.StatusNotifierWatcher",
		                                         G_BUS_NAME_WATCHER_FLAGS_NONE, appeared, vanished,
		                                         this, nullptr);
		return true;
	}

	void erase(std::map<Key, std::shared_ptr<Item>>::iterator it)
	{
		it->second->active = false;
		g_dbus_connection_unregister_object(it->second->connection, it->second->registration);
		g_dbus_connection_close_sync(it->second->connection, nullptr, nullptr);
		items.erase(it);
	}

	void process(const std::map<Key, State>& states, bool changed)
	{
		g_main_context_push_thread_default(context);
		if (changed && (!states.empty() || connection) && init())
		{
			for (auto it = items.begin(); it != items.end();)
			{
				if (states.count(it->first) == 0 ||
				    states.at(it->first).incarnation != it->second->state.incarnation)
					erase(it++);
				else
					++it;
			}
			for (const auto& [key, state] : states)
			{
				auto it = items.find(key);
				if (it == items.end())
				{
					auto item = std::make_shared<Item>();
					item->owner = this;
					item->key = key;
					item->state = state;
					/* A unique bus owner per icon lets watchers remove individual deleted icons. */
					item->connection = connect();
					if (!item->connection)
						continue;
					item->path = "/StatusNotifierItem/w" + std::to_string(key.first) + "i" +
					             std::to_string(key.second);
					static const GDBusInterfaceVTable table = { method, property, nullptr, {} };
					auto* reference = new std::shared_ptr<Item>(item);
					item->registration = g_dbus_connection_register_object(
					    item->connection, item->path.c_str(), node->interfaces[0], &table,
					    reference, [](gpointer data)
					    { delete static_cast<std::shared_ptr<Item>*>(data); }, nullptr);
					if (!item->registration)
					{
						delete reference;
						continue;
					}
					items.emplace(key, item);
					if (host)
						registerItem(*item);
				}
				else
				{
					auto& item = *it->second;
					item.state = state;
					for (const auto* signal : { "NewIcon", "NewToolTip", "NewTitle", "NewStatus" })
						g_dbus_connection_emit_signal(
						    item.connection, nullptr, item.path.c_str(),
						    "org.kde.StatusNotifierItem", signal,
						    std::string(signal) == "NewStatus"
						        ? g_variant_new("(s)", state.hidden ? "Passive" : "Active")
								: nullptr,
						    nullptr);
				}
			}
			if (!items.empty() && !timer)
				timer = SDL_AddTimer(100, tick, nullptr);
			else if (items.empty() && timer)
			{
				SDL_RemoveTimer(timer);
				timer = 0;
			}
		}
		/* Bound the D-Bus work so a busy tray cannot starve window painting. */
		for (int i = 0; i < 32 && g_main_context_iteration(context, FALSE); i++)
		{
		}
		g_main_context_pop_thread_default(context);
	}

	~Impl()
	{
		if (timer)
			SDL_RemoveTimer(timer);
		if (watcher)
			g_bus_unwatch_name(watcher);
		while (!items.empty())
			erase(items.begin());
		if (node)
			g_dbus_node_info_unref(node);
		if (connection)
		{
			g_dbus_connection_close_sync(connection, nullptr, nullptr);
			g_object_unref(connection);
		}
		while (g_main_context_iteration(context, FALSE))
		{
		}
		g_main_context_unref(context);
	}
#endif
};

SdlRailTray::SdlRailTray(Notify notify) : _impl(std::make_unique<Impl>())
{
	_impl->notify = std::move(notify);
}

SdlRailTray::~SdlRailTray() = default;

void SdlRailTray::update(Key key, bool fresh, const char* title, const SdlRailIcon* icon,
                         const uint32_t* version, const bool* hidden)
{
	std::scoped_lock lock(_impl->mutex);
	if (_impl->wanted.count(key) == 0 && _impl->wanted.size() >= 512)
		return;
	auto& state = _impl->wanted[key];
	if (fresh || state.incarnation == 0)
	{
		state = {};
		state.incarnation = ++_impl->nextIncarnation;
	}
	if (title)
		state.title = title;
	if (icon)
		state.icon = *icon;
	if (version)
		state.version = *version;
	if (hidden)
		state.hidden = *hidden;
	_impl->dirty = true;
}

void SdlRailTray::remove(Key key)
{
	std::scoped_lock lock(_impl->mutex);
	_impl->wanted.erase(key);
	_impl->dirty = true;
}

void SdlRailTray::clear()
{
	std::scoped_lock lock(_impl->mutex);
	_impl->wanted.clear();
	_impl->dirty = true;
}

void SdlRailTray::process()
{
#ifdef WITH_SDL_GIO_TRAY
	std::map<Key, Impl::State> states;
	bool changed = false;
	{
		std::scoped_lock lock(_impl->mutex);
		changed = _impl->dirty;
		if (changed)
		{
			states = _impl->wanted;
			_impl->dirty = false;
		}
	}
	_impl->process(states, changed);
#endif
}
