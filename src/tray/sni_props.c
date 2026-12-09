// SPDX-License-Identifier: AGPL-3.0-or-later
// Copyright (C) 2026 creations

#define _XOPEN_SOURCE 700
#include "tray/internal.h"

#include "tray/sni.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <dbus/dbus.h>

const char gsni_introspect_xml[] =
	"<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\""
	" \"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
	"<node>"
	" <interface name=\"" IFACE_INTROSPECT "\">"
	"  <method name=\"Introspect\"><arg name=\"data\" type=\"s\" direction=\"out\"/></method>"
	" </interface>"
	" <interface name=\"" IFACE_PROPS "\">"
	"  <method name=\"Get\">"
	"   <arg name=\"interface\" type=\"s\" direction=\"in\"/>"
	"   <arg name=\"property\" type=\"s\" direction=\"in\"/>"
	"   <arg name=\"value\" type=\"v\" direction=\"out\"/>"
	"  </method>"
	"  <method name=\"GetAll\">"
	"   <arg name=\"interface\" type=\"s\" direction=\"in\"/>"
	"   <arg name=\"props\" type=\"a{sv}\" direction=\"out\"/>"
	"  </method>"
	" </interface>"
	" <interface name=\"" ITEM_IFACE "\">"
	"  <property name=\"Category\" type=\"s\" access=\"read\"/>"
	"  <property name=\"Id\" type=\"s\" access=\"read\"/>"
	"  <property name=\"Title\" type=\"s\" access=\"read\"/>"
	"  <property name=\"Status\" type=\"s\" access=\"read\"/>"
	"  <property name=\"IconName\" type=\"s\" access=\"read\"/>"
	"  <property name=\"IconPixmap\" type=\"a(iiay)\" access=\"read\"/>"
	"  <property name=\"OverlayIconName\" type=\"s\" access=\"read\"/>"
	"  <property name=\"OverlayIconPixmap\" type=\"a(iiay)\" access=\"read\"/>"
	"  <property name=\"AttentionIconName\" type=\"s\" access=\"read\"/>"
	"  <property name=\"AttentionIconPixmap\" type=\"a(iiay)\" access=\"read\"/>"
	"  <property name=\"ToolTip\" type=\"(sa(iiay)ss)\" access=\"read\"/>"
	"  <property name=\"Menu\" type=\"o\" access=\"read\"/>"
	"  <property name=\"ItemIsMenu\" type=\"b\" access=\"read\"/>"
	"  <property name=\"WindowId\" type=\"u\" access=\"read\"/>"
	"  <method name=\"Activate\"><arg type=\"i\"/><arg type=\"i\"/></method>"
	"  <method name=\"SecondaryActivate\"><arg type=\"i\"/><arg type=\"i\"/></method>"
	"  <method name=\"ContextMenu\"><arg type=\"i\"/><arg type=\"i\"/></method>"
	"  <method name=\"Scroll\"><arg type=\"i\"/><arg type=\"s\"/></method>"
	" </interface>"
	"</node>";

static void append_variant_pixmaps(DBusMessageIter *parent, const struct sni_pixmap *pm,
								   size_t n) {
	DBusMessageIter v, a;
	dbus_message_iter_open_container(parent, DBUS_TYPE_VARIANT, "a(iiay)", &v);
	dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "(iiay)", &a);
	for (size_t i = 0; i < n; i++) {
		DBusMessageIter st, bytes;
		dbus_int32_t w = pm[i].w, h = pm[i].h;
		const unsigned char *data = pm[i].argb;
		dbus_message_iter_open_container(&a, DBUS_TYPE_STRUCT, NULL, &st);
		dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &w);
		dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &h);
		dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &bytes);
		dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &data, w * h * 4);
		dbus_message_iter_close_container(&st, &bytes);
		dbus_message_iter_close_container(&a, &st);
	}
	dbus_message_iter_close_container(&v, &a);
	dbus_message_iter_close_container(parent, &v);
}

static void append_variant_tooltip(DBusMessageIter *parent, const struct sni_cfg *cfg) {
	DBusMessageIter v, st, pixmap;
	dbus_message_iter_open_container(parent, DBUS_TYPE_VARIANT, "(sa(iiay)ss)", &v);
	dbus_message_iter_open_container(&v, DBUS_TYPE_STRUCT, NULL, &st);
	const char *empty = "";
	const char *name = "grabit";
	const char *body = cfg->tooltip_body ? cfg->tooltip_body : "";
	dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &empty);
	dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "(iiay)", &pixmap);
	dbus_message_iter_close_container(&st, &pixmap);
	dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &name);
	dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &body);
	dbus_message_iter_close_container(&v, &st);
	dbus_message_iter_close_container(parent, &v);
}

bool gsni_append_property_value(DBusMessageIter *parent, const char *name, const void *ud) {
	const struct sni_cfg *cfg = ud;
	static const char *const STRINGS[][2] = {
		{"Category", "ApplicationStatus"},
		{"Id", "grabit"},
		{"Title", "grabit"},
		{"Status", "Active"},
		{"OverlayIconName", ""},
		{"AttentionIconName", ""},
	};
	for (size_t i = 0; i < sizeof STRINGS / sizeof STRINGS[0]; i++) {
		if (strcmp(name, STRINGS[i][0]) != 0) continue;
		gsni_append_variant(parent, DBUS_TYPE_STRING, &STRINGS[i][1]);
		return true;
	}
	if (strcmp(name, "IconName") == 0) {
		gsni_append_variant(parent, DBUS_TYPE_STRING, &cfg->icon_name);
		return true;
	}
	if (strcmp(name, "WindowId") == 0) {
		gsni_append_variant(parent, DBUS_TYPE_UINT32, &(dbus_uint32_t){0});
		return true;
	}
	if (strcmp(name, "ItemIsMenu") == 0) {
		gsni_append_variant(parent, DBUS_TYPE_BOOLEAN, &(dbus_bool_t){FALSE});
		return true;
	}
	if (strcmp(name, "IconPixmap") == 0) {
		append_variant_pixmaps(parent, cfg->pixmaps, cfg->n_pixmaps);
		return true;
	}
	if (strcmp(name, "OverlayIconPixmap") == 0 || strcmp(name, "AttentionIconPixmap") == 0) {
		append_variant_pixmaps(parent, NULL, 0);
		return true;
	}
	if (strcmp(name, "ToolTip") == 0) {
		append_variant_tooltip(parent, cfg);
		return true;
	}
	if (strcmp(name, "Menu") == 0) {
		gsni_append_variant(parent, DBUS_TYPE_OBJECT_PATH, &(const char *){MENU_PATH});
		return true;
	}
	return false;
}

const char *const gsni_all_prop_names[] = {
	"Category",
	"Id",
	"Title",
	"Status",
	"IconName",
	"IconPixmap",
	"OverlayIconName",
	"OverlayIconPixmap",
	"AttentionIconName",
	"AttentionIconPixmap",
	"ToolTip",
	"Menu",
	"ItemIsMenu",
	"WindowId",
	NULL,
};

DBusHandlerResult gsni_handle_props(DBusConnection *bus, DBusMessage *msg, const char *member,
									const struct gsni_props *p) {
	bool all = strcmp(member, "GetAll") == 0;
	if (!all && strcmp(member, "Get") != 0) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
	const char *iface = NULL, *prop = NULL;
	if (all ? !dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID)
			: !dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING,
									 &prop, DBUS_TYPE_INVALID))
		return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
	if (strcmp(iface, p->iface) != 0 && !(all && p->get_all_any_iface && !iface[0]))
		return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;

	DBusMessage *reply = dbus_message_new_method_return(msg);
	if (!reply) return DBUS_HANDLER_RESULT_NEED_MEMORY;
	DBusMessageIter args, dict;
	dbus_message_iter_init_append(reply, &args);
	if (!all) {
		if (!p->append(&args, prop, p->ud)) {
			dbus_message_unref(reply);
			return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
		}
		return gsni_send_reply(bus, reply);
	}
	dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &dict);
	for (size_t i = 0; p->names[i]; i++) {
		DBusMessageIter entry;
		dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
		dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &p->names[i]);
		p->append(&entry, p->names[i], p->ud);
		dbus_message_iter_close_container(&dict, &entry);
	}
	dbus_message_iter_close_container(&args, &dict);
	return gsni_send_reply(bus, reply);
}
