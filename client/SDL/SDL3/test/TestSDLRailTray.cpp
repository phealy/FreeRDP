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
#include "../sdl_rail_tray.hpp"
#include "../sdl_rail_window.hpp"

#include <gio/gio.h>
#include <iostream>
#include <vector>

struct Reply
{
	GVariant* value = nullptr;
	GError* error = nullptr;
	bool done = false;
	~Reply()
	{
		if (value)
			g_variant_unref(value);
		if (error)
			g_error_free(error);
	}
};

static void require(bool condition, const char* description)
{
	if (!condition)
	{
		std::cerr << description << "\n";
		std::exit(1);
	}
}

static void step(SdlRailTray& tray)
{
	tray.process();
	for (int i = 0; i < 32 && g_main_context_iteration(nullptr, FALSE); i++)
	{
	}
	g_usleep(1000);
}

static void call(SdlRailTray& tray, GDBusConnection* client, const std::string& destination,
                 const char* path, const char* interface, const char* method, GVariant* args,
                 Reply& reply)
{
	g_dbus_connection_call(
	    client, destination.c_str(), path, interface, method, args, nullptr, G_DBUS_CALL_FLAGS_NONE,
	    1000, nullptr,
	    [](GObject* source, GAsyncResult* result, gpointer data)
	    {
		    auto& reply = *static_cast<Reply*>(data);
		    reply.value =
		        g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &reply.error);
		    reply.done = true;
	    },
	    &reply);
	for (int i = 0; i < 2000 && !reply.done; i++)
		step(tray);
	require(reply.done, "D-Bus call did not complete");
}

int main()
{
	require(SDL_Init(SDL_INIT_EVENTS), "SDL initialization failed");
	auto* bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	g_test_dbus_up(bus);
	auto* service = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
	require(service != nullptr, "private test bus unavailable");
	auto* client = g_dbus_connection_new_for_address_sync(
	    g_test_dbus_get_bus_address(bus),
	    static_cast<GDBusConnectionFlags>(G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
		                                  G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
	    nullptr, nullptr, nullptr);
	require(client != nullptr, "private D-Bus client unavailable");
	auto* node = g_dbus_node_info_new_for_xml(
	    "<node><interface name='org.kde.StatusNotifierWatcher'>"
	    "<method name='RegisterStatusNotifierItem'><arg type='s' direction='in'/></method>"
	    "</interface></node>",
	    nullptr);
	std::vector<std::pair<std::string, std::string>> registered;
	static const GDBusInterfaceVTable table = {
		[](GDBusConnection*, const gchar* sender, const gchar*, const gchar*, const gchar*,
		   GVariant* parameters, GDBusMethodInvocation* invocation, gpointer data)
		{
		    const gchar* path = nullptr;
		    g_variant_get(parameters, "(&s)", &path);
		    static_cast<std::vector<std::pair<std::string, std::string>>*>(data)->emplace_back(
		        sender, path);
		    g_dbus_method_invocation_return_value(invocation, nullptr);
		},
		nullptr,
		nullptr,
		{}
	};
	const auto object =
	    g_dbus_connection_register_object(service, "/StatusNotifierWatcher", node->interfaces[0],
		                                  &table, &registered, nullptr, nullptr);
	require(object != 0, "mock watcher registration failed");
	guint name = g_bus_own_name_on_connection(service, "org.kde.StatusNotifierWatcher",
	                                          G_BUS_NAME_OWNER_FLAGS_NONE, nullptr, nullptr,
	                                          nullptr, nullptr);
	using Event = std::pair<SdlRailTray::Key, uint32_t>;
	std::vector<Event> events;
	std::vector<SDL_Point> points;
	std::vector<std::string> tokens;
	{
		SdlRailTray tray(
		    [&](SdlRailTray::Key key, uint32_t message, const SDL_Point& point,
			    const std::string& token)
		    {
			    events.emplace_back(key, message);
			    points.push_back(point);
			    tokens.push_back(token);
		    });
		const SdlRailIcon icon{ 1, 1, { 1, 2, 3, 255 } };
		const uint32_t version = 4;
		tray.update({ 42, 7 }, true, "Synthetic Teams", &icon, &version, nullptr);
		tray.update({ 42, 8 }, true, "Another icon", nullptr, nullptr, nullptr);
		for (int i = 0; i < 2000 && registered.size() != 2; i++)
			step(tray);
		require(registered.size() == 2, "multiple icons were not registered");
		const char* path = "/StatusNotifierItem/w42i7";
		const auto owner = [&registered](const char* path)
		{
			for (auto it = registered.rbegin(); it != registered.rend(); ++it)
				if (it->second == path)
					return it->first;
			require(false, "notification owner not registered");
			return std::string{};
		};
		std::string destination = owner(path);
		require(destination != owner("/StatusNotifierItem/w42i8"),
		        "notification icons share a bus owner");
		Reply properties;
		call(tray, client, destination, path, "org.freedesktop.DBus.Properties", "GetAll",
		     g_variant_new("(s)", "org.kde.StatusNotifierItem"), properties);
		require(properties.value != nullptr, "notification icon properties unavailable");
		GVariant* values = nullptr;
		g_variant_get(properties.value, "(@a{sv})", &values);
		const char* title = nullptr;
		require(g_variant_lookup(values, "Title", "&s", &title) &&
		            std::string(title) == "Synthetic Teams",
		        "notification title incorrect");
		auto* pixmaps = g_variant_lookup_value(values, "IconPixmap", G_VARIANT_TYPE("a(iiay)"));
		require(pixmaps && g_variant_n_children(pixmaps) == 1, "notification image missing");
		auto* pixmap = g_variant_get_child_value(pixmaps, 0);
		gint width = 0, height = 0;
		GVariant* bytes = nullptr;
		g_variant_get(pixmap, "(ii@ay)", &width, &height, &bytes);
		gsize count = 0;
		auto* data = static_cast<const guint8*>(g_variant_get_fixed_array(bytes, &count, 1));
		require(width == 1 && height == 1 && count == 4 && data[0] == 255 && data[1] == 3 &&
		            data[2] == 2 && data[3] == 1,
		        "ARGB network order incorrect");
		g_variant_unref(bytes);
		g_variant_unref(pixmap);
		g_variant_unref(pixmaps);
		g_variant_unref(values);
		Reply provided;
		call(tray, client, destination, path, "org.kde.StatusNotifierItem",
		     "ProvideXdgActivationToken", g_variant_new("(s)", "synthetic-activation-token"),
		     provided);
		require(!provided.error, "activation token rejected");
		Reply activate;
		call(tray, client, destination, path, "org.kde.StatusNotifierItem", "Activate",
		     g_variant_new("(ii)", 10, 20), activate);
		require(!activate.error && events == std::vector<Event>{ { { 42, 7 }, 0x400 } },
		        "version-4 notification activation incorrect");
		require(points.back().x == 10 && points.back().y == 20 &&
		            tokens.back() == "synthetic-activation-token",
		        "activation coordinates or token lost");
		Reply menu;
		call(tray, client, destination, path, "org.kde.StatusNotifierItem", "ContextMenu",
		     g_variant_new("(ii)", 10, 20), menu);
		require(!menu.error && events.back() == Event{ { 42, 7 }, 0x7B },
		        "notification context menu incorrect");
		require(points.back().x == 10 && points.back().y == 20 && tokens.back().empty(),
		        "menu coordinates lost or activation token reused");
		const bool hidden = true;
		tray.update({ 42, 7 }, false, nullptr, nullptr, nullptr, &hidden);
		step(tray);
		Reply status;
		call(tray, client, destination, path, "org.freedesktop.DBus.Properties", "Get",
		     g_variant_new("(ss)", "org.kde.StatusNotifierItem", "Status"), status);
		require(status.value != nullptr, "updated notification status unavailable");
		GVariant* value = nullptr;
		g_variant_get(status.value, "(@v)", &value);
		auto* unboxed = g_variant_get_variant(value);
		require(std::string(g_variant_get_string(unboxed, nullptr)) == "Passive",
		        "hidden notification state not preserved");
		g_variant_unref(unboxed);
		g_variant_unref(value);
		Reply pending;
		g_dbus_connection_call(
		    client, destination.c_str(), path, "org.kde.StatusNotifierItem", "Activate",
		    g_variant_new("(ii)", 10, 20), nullptr, G_DBUS_CALL_FLAGS_NONE, 1000, nullptr,
		    [](GObject* source, GAsyncResult* result, gpointer data)
		    {
			    auto& reply = *static_cast<Reply*>(data);
			    reply.value =
			        g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &reply.error);
			    reply.done = true;
		    },
		    &pending);
		g_usleep(20000);
		const size_t oldEventCount = events.size();
		tray.update({ 42, 7 }, true, "Recreated icon", nullptr, nullptr, nullptr);
		for (int i = 0; i < 2000 && registered.size() != 3; i++)
			step(tray);
		require(registered.size() == 3, "recreated notification was not registered");
		const std::string previousOwner = destination;
		destination = owner(path);
		for (int i = 0; i < 2000 && !pending.done; i++)
			step(tray);
		require(pending.done && pending.error && events.size() == oldEventCount,
		        "old notification click reached the recreated icon");
		require(destination != previousOwner, "recreated notification retained its bus owner");
		Reply previous;
		call(tray, client, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
		     "NameHasOwner", g_variant_new("(s)", previousOwner.c_str()), previous);
		gboolean alive = TRUE;
		require(previous.value != nullptr, "old notification owner query failed");
		g_variant_get(previous.value, "(b)", &alive);
		require(!alive, "old notification owner still alive");
		events.clear();
		Reply legacy;
		call(tray, client, destination, path, "org.kde.StatusNotifierItem", "Activate",
		     g_variant_new("(ii)", 10, 20), legacy);
		require(!legacy.error &&
		            events == std::vector<Event>{ { { 42, 7 }, 0x201 }, { { 42, 7 }, 0x202 } },
		        "recreated notification retained stale version");
		g_bus_unown_name(name);
		for (int i = 0; i < 50; i++)
			step(tray);
		name = g_bus_own_name_on_connection(service, "org.kde.StatusNotifierWatcher",
		                                    G_BUS_NAME_OWNER_FLAGS_NONE, nullptr, nullptr, nullptr,
		                                    nullptr);
		for (int i = 0; i < 2000 && registered.size() != 5; i++)
			step(tray);
		require(registered.size() == 5, "notification icons lost after watcher restart");
		tray.remove({ 42, 7 });
		step(tray);
		Reply removed;
		call(tray, client, destination, path, "org.freedesktop.DBus.Properties", "GetAll",
		     g_variant_new("(s)", "org.kde.StatusNotifierItem"), removed);
		require(removed.error != nullptr, "deleted notification icon remains exported");
		Reply removedOwner;
		call(tray, client, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
		     "NameHasOwner", g_variant_new("(s)", destination.c_str()), removedOwner);
		require(removedOwner.value != nullptr, "deleted notification owner query failed");
		g_variant_get(removedOwner.value, "(b)", &alive);
		require(!alive, "deleted notification retained its bus owner");
		Reply remaining;
		call(tray, client, owner("/StatusNotifierItem/w42i8"), "/StatusNotifierItem/w42i8",
		     "org.freedesktop.DBus.Properties", "GetAll",
		     g_variant_new("(s)", "org.kde.StatusNotifierItem"), remaining);
		require(remaining.value != nullptr, "deleting one icon removed another icon");
		tray.clear();
		step(tray);
		Reply cleared;
		call(tray, client, owner("/StatusNotifierItem/w42i8"), "/StatusNotifierItem/w42i8",
		     "org.freedesktop.DBus.Properties", "GetAll",
		     g_variant_new("(s)", "org.kde.StatusNotifierItem"), cleared);
		require(cleared.error != nullptr, "disconnect left an exported notification icon");
	}
	std::string abandonedOwner;
	{
		SdlRailTray tray([&events](SdlRailTray::Key key, uint32_t message, const SDL_Point&,
		                           const std::string&) { events.emplace_back(key, message); });
		tray.update({ 42, 9 }, true, "Teardown icon", nullptr, nullptr, nullptr);
		for (int i = 0; i < 2000 && registered.size() != 6; i++)
			step(tray);
		require(registered.size() == 6, "teardown notification was not registered");
		abandonedOwner = registered.back().first;
	}
	{
		SdlRailTray tray([](SdlRailTray::Key, uint32_t, const SDL_Point&, const std::string&) {});
		Reply abandoned;
		call(tray, client, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
		     "NameHasOwner", g_variant_new("(s)", abandonedOwner.c_str()), abandoned);
		gboolean alive = TRUE;
		require(abandoned.value != nullptr, "teardown notification owner query failed");
		g_variant_get(abandoned.value, "(b)", &alive);
		require(!alive, "tray destruction left an active notification owner");
	}
	g_bus_unown_name(name);
	g_dbus_connection_unregister_object(service, object);
	g_dbus_node_info_unref(node);
	g_dbus_connection_close_sync(client, nullptr, nullptr);
	g_object_unref(client);
	g_dbus_connection_close_sync(service, nullptr, nullptr);
	g_object_unref(service);
	g_test_dbus_down(bus);
	g_object_unref(bus);
	SDL_Quit();
	return 0;
}
