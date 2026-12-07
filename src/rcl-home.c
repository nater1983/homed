#include "rcl-home.h"
#include "rcl-nss.h"
#include <pwd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <utmpx.h>
#include <limits.h>
#include <unistd.h>

#define OBJECT_PATH "/org/freedesktop/home1"

struct _RclHome {
    GDBusNodeInfo *node;
    GDBusConnection *connection;
    guint registration_id;
    GPtrArray *homes;
    GHashTable *homes_by_uid;
};
typedef struct {
    uid_t uid; gid_t gid;
    gchar *name, *real_name, *home_directory, *shell, *name_path, *uid_path;
    guint name_registration_id, uid_registration_id;
} HomeEntry;

static void home_method_call(GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *, GVariant *, GDBusMethodInvocation *, gpointer);
static GVariant *home_get_property(GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *, GError **, gpointer);
static const gchar xml[] =
"<node>"
"<interface name='org.freedesktop.home1.Manager'>"
"<method name='GetUserRecordByUID'><arg name='uid' type='u' direction='in'/><arg name='user_record' type='s' direction='out'/><arg name='incomplete' type='b' direction='out'/><arg name='bus_path' type='o' direction='out'/></method>"
"<method name='GetUserRecordByName'><arg name='user_name' type='s' direction='in'/><arg name='user_record' type='s' direction='out'/><arg name='incomplete' type='b' direction='out'/><arg name='bus_path' type='o' direction='out'/></method>"
"<method name='GetUserRecordByPID'><arg name='pid' type='u' direction='in'/><arg name='record' type='a{sv}' direction='out'/><arg name='incomplete' type='b' direction='out'/></method>"
"<method name='GetHomeByName'><arg name='user_name' type='s' direction='in'/><arg name='uid' type='u' direction='out'/><arg name='home_state' type='s' direction='out'/><arg name='gid' type='u' direction='out'/><arg name='real_name' type='s' direction='out'/><arg name='home_directory' type='s' direction='out'/><arg name='shell' type='s' direction='out'/><arg name='bus_path' type='o' direction='out'/></method>"
"<method name='GetHomeByUID'><arg name='uid' type='u' direction='in'/><arg name='user_name' type='s' direction='out'/><arg name='home_state' type='s' direction='out'/><arg name='gid' type='u' direction='out'/><arg name='real_name' type='s' direction='out'/><arg name='home_directory' type='s' direction='out'/><arg name='shell' type='s' direction='out'/><arg name='bus_path' type='o' direction='out'/></method>"
"<method name='ListHomes'><arg name='home_areas' type='a(susussso)' direction='out'/></method>"
"<property name='AutoLogin' type='a(sso)' access='read'/>"
"</interface><interface name='org.freedesktop.home1.Home'>"
"<method name='Activate'><arg name='secret' type='s' direction='in'/></method><method name='Deactivate'/><method name='Lock'/><method name='Unlock'><arg name='secret' type='s' direction='in'/></method>"
"<method name='Resize'><arg name='disk_size' type='t' direction='in'/><arg name='secret' type='s' direction='in'/></method>"
"<property name='UserName' type='s' access='read'><annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='const'/></property><property name='UID' type='u' access='read'/><property name='GID' type='u' access='read'/>"
"<property name='RealName' type='s' access='read'/><property name='HomeDirectory' type='s' access='read'/><property name='Shell' type='s' access='read'/>"
"<property name='State' type='s' access='read'><annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='false'/></property><property name='Service' type='s' access='read'/>"
"<property name='UnixRecord' type='(suusss)' access='read'/><property name='UserRecord' type='(sb)' access='read'><annotation name='org.freedesktop.DBus.Property.EmitsChangedSignal' value='invalidates'/></property>"
"<signal name='Changed'/><signal name='Removed'/></interface></node>";

static gchar *
home_name_object_path(const gchar *name)
{
    GString *path = g_string_new("/org/freedesktop/home1/home/");

    if (name == NULL || *name == '\0') {
        g_string_append_c(path, '_');
        return g_string_free(path, FALSE);
    }

    for (const guchar *p = (const guchar *) name; *p != '\0'; p++) {
        if (g_ascii_isalpha(*p) || (p != (const guchar *) name && g_ascii_isdigit(*p)))
            g_string_append_c(path, (gchar) *p);
        else
            g_string_append_printf(path, "_%02x", *p);
    }

    return g_string_free(path, FALSE);
}

static gchar *
home_uid_object_path(uid_t uid)
{
    return g_strdup_printf("/org/freedesktop/home1/home/%u", (guint) uid);
}

static gboolean valid_user_name(const gchar *name) {
    long login_name_max;
    gsize length;

    if (name == NULL || (!g_ascii_isalpha(name[0]) && name[0] != '_'))
        return FALSE;

    for (const gchar *p = name + 1; *p != '\0'; p++)
        if (!g_ascii_isalnum(*p) && *p != '_' && *p != '-')
            return FALSE;

    length = strlen(name);
    login_name_max = sysconf(_SC_LOGIN_NAME_MAX);
    if (login_name_max <= 0)
        login_name_max = NAME_MAX;

    return length <= (gsize) login_name_max &&
           length <= NAME_MAX &&
           length < sizeof(((struct utmpx *) 0)->ut_user);
}


/*
 * This is an availability check for conventional NSS home directories.
 * It does not represent systemd-homed storage activation or mount state.
 */
static const gchar *home_state(const gchar *home_directory) {
    struct stat st;

    if (!home_directory || !*home_directory)
        return "inactive";

    if (stat(home_directory, &st) != 0 || !S_ISDIR(st.st_mode))
        return "inactive";

    if (access(home_directory, R_OK | X_OK) != 0)
        return "inactive";

    return "active";
}
static void home_entry_free(gpointer data) {
    HomeEntry *h = data; if (!h) return;
    g_free(h->name); g_free(h->real_name); g_free(h->home_directory); g_free(h->shell);
    g_free(h->name_path); g_free(h->uid_path); g_free(h);
}
static const GDBusInterfaceVTable home_vtable = { .method_call = home_method_call, .get_property = home_get_property };

static gboolean register_home_entry(RclHome *self, const struct passwd *pw, GError **error) {
    gpointer key = GUINT_TO_POINTER((guint) pw->pw_uid);
    if (g_hash_table_contains(self->homes_by_uid, key)) return TRUE;
    HomeEntry *h = g_new0(HomeEntry, 1);
    h->uid = pw->pw_uid; h->gid = pw->pw_gid;
    h->name = g_strdup(pw->pw_name ? pw->pw_name : "");
    h->real_name = g_strdup(pw->pw_gecos ? pw->pw_gecos : "");
    h->home_directory = g_strdup(pw->pw_dir ? pw->pw_dir : "");
    h->shell = g_strdup(rcl_nss_user_shell(pw));
    h->name_path = home_name_object_path(h->name);
    h->uid_path = home_uid_object_path(h->uid);
    h->name_registration_id = g_dbus_connection_register_object(self->connection, h->name_path,
        self->node->interfaces[1], &home_vtable, h, NULL, error);
    if (!h->name_registration_id) { home_entry_free(h); return FALSE; }
    h->uid_registration_id = g_dbus_connection_register_object(self->connection, h->uid_path,
        self->node->interfaces[1], &home_vtable, h, NULL, error);
    if (!h->uid_registration_id) {
        g_dbus_connection_unregister_object(self->connection, h->name_registration_id);
        h->name_registration_id = 0;
        home_entry_free(h);
        return FALSE;
    }
    g_ptr_array_add(self->homes, h); g_hash_table_insert(self->homes_by_uid, key, h);
    return TRUE;
}

static void return_home(RclHome *self, GDBusMethodInvocation *inv,
                        const struct passwd *pw, gboolean by_name) {
    HomeEntry *home = g_hash_table_lookup(self->homes_by_uid,
                                          GUINT_TO_POINTER((guint) pw->pw_uid));
    const gchar *path = by_name ? home->name_path : home->uid_path;
    const gchar *gecos = pw->pw_gecos ? pw->pw_gecos : "";
    const gchar *state = home_state(pw->pw_dir);
    if (by_name)
        g_dbus_method_invocation_return_value(inv, g_variant_new("(usussso)",
            (guint32)pw->pw_uid, state, (guint32)pw->pw_gid, gecos,
            pw->pw_dir ? pw->pw_dir : "", rcl_nss_user_shell(pw), path));
    else
        g_dbus_method_invocation_return_value(inv, g_variant_new("(ssussso)",
            pw->pw_name ? pw->pw_name : "", state, (guint32)pw->pw_gid,
            gecos, pw->pw_dir ? pw->pw_dir : "", rcl_nss_user_shell(pw), path));
}

static gchar *
user_record_json(const struct passwd *user)
{
    g_autoptr(JsonNode) node = json_node_new(JSON_NODE_OBJECT);
    json_node_take_object(node, rcl_nss_user_record(user, "nss"));
    return json_to_string(node, FALSE);
}

static void
return_user_record(RclHome *self, GDBusMethodInvocation *inv,
                   const struct passwd *user, gboolean by_uid)
{
    g_autoptr(GError) error = NULL;

    if (!register_home_entry(self, user, &error)) {
        g_dbus_method_invocation_return_gerror(inv, error);
        return;
    }

    const HomeEntry *home = g_hash_table_lookup(self->homes_by_uid,
                                               GUINT_TO_POINTER((guint) user->pw_uid));
    g_autofree gchar *json = user_record_json(user);
    g_dbus_method_invocation_return_value(inv, g_variant_new("(sbo)", json, TRUE, by_uid ? home->uid_path : home->name_path));
}

static void return_user_record_by_pid(GDBusMethodInvocation *inv, const struct passwd *pw) {
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "userName", g_variant_new_string(pw->pw_name ? pw->pw_name : ""));
    g_variant_builder_add(&b, "{sv}", "uid", g_variant_new_uint32((guint32)pw->pw_uid));
    g_variant_builder_add(&b, "{sv}", "gid", g_variant_new_uint32((guint32)pw->pw_gid));
    g_variant_builder_add(&b, "{sv}", "realName", g_variant_new_string(pw->pw_gecos ? pw->pw_gecos : ""));
    g_variant_builder_add(&b, "{sv}", "homeDirectory", g_variant_new_string(pw->pw_dir ? pw->pw_dir : ""));
    g_variant_builder_add(&b, "{sv}", "shell", g_variant_new_string(rcl_nss_user_shell(pw)));
    g_variant_builder_add(&b, "{sv}", "service", g_variant_new_string("nss"));
    g_variant_builder_add(&b, "{sv}", "disposition",
                          g_variant_new_string(rcl_nss_user_disposition(pw)));
    /* NSS has no managed-storage, binding, secret, or signature metadata. */
    g_dbus_method_invocation_return_value(inv, g_variant_new("(a{sv}b)", &b, TRUE));
}

/* Reject invalid or out-of-range PIDs before constructing procfs paths.
 * Read the process directory through a pinned descriptor to avoid resolving
 * the numeric PID a second time after opening it. */
static struct passwd *passwd_for_pid(guint32 pid) {
    if (pid == 0 || (guint64) pid > G_MAXINT)
        return NULL;

    g_autofree gchar *directory = g_strdup_printf("/proc/%u", pid);
    int proc_fd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (proc_fd < 0)
        return NULL;
    int status_fd = openat(proc_fd, "status", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    close(proc_fd);
    if (status_fd < 0)
        return NULL;

    gchar buffer[8192];
    ssize_t n = read(status_fd, buffer, sizeof(buffer) - 1);
    close(status_fd);
    if (n <= 0)
        return NULL;
    buffer[n] = '\0';
    const gchar *line = buffer;
    while (*line) {
        if (g_str_has_prefix(line, "Uid:")) {
            const gchar *value = line + 4;
            while (*value == ' ' || *value == '\t') value++;
            errno = 0;
            gchar *end = NULL;
            guint64 parsed = g_ascii_strtoull(value, &end, 10);
            if (errno != 0 || end == value || parsed > G_MAXUINT32 ||
                (*end != ' ' && *end != '\t' && *end != '\n'))
                return NULL;
            return getpwuid((uid_t) parsed);
        }
        const gchar *next = strchr(line, '\n');
        if (next == NULL) break;
        line = next + 1;
    }
    return NULL;
}

static void method_call_unlocked(const gchar *method, GVariant *params, const guint32 *caller_uid,
                                 GDBusMethodInvocation *inv, gpointer data) {
    RclHome *self = data; struct passwd *pw = NULL;
    if (g_str_equal(method, "GetUserRecordByUID")) {
        guint uid;
        g_variant_get(params, "(u)", &uid);
        if (uid == G_MAXUINT32) {
            g_dbus_method_invocation_return_dbus_error(inv,
                "org.freedesktop.DBus.Error.InvalidArgs",
                "The UID value is invalid");
            return;
        }
        pw = getpwuid((uid_t) uid);
        if (pw) { return_user_record(self, inv, pw, TRUE); return; }
        goto no_home;
    }
    if (g_str_equal(method, "GetUserRecordByName")) {
        const gchar *name; g_variant_get(params,"(&s)",&name);
        pw = caller_uid != NULL ? getpwuid((uid_t) *caller_uid) : getpwnam(name);
        if (pw) { return_user_record(self,inv,pw, FALSE); return; } goto no_home;
    }
    if (g_str_equal(method, "GetUserRecordByPID")) {
        guint pid; g_variant_get(params,"(u)",&pid); pw=passwd_for_pid(pid);
        if (pw) { return_user_record_by_pid(inv,pw); return; } goto no_user;
    }
    if (g_str_equal(method, "GetHomeByName")) {
        const gchar *name; GError *e=NULL; g_variant_get(params,"(&s)",&name);
        pw = caller_uid != NULL ? getpwuid((uid_t) *caller_uid) : getpwnam(name);
        if (!pw) goto no_home;
        if (!register_home_entry(self,pw,&e)) { g_dbus_method_invocation_return_gerror(inv,e); g_clear_error(&e); return; }
        return_home(self, inv, pw, TRUE); return;
    }
    if (g_str_equal(method, "GetHomeByUID")) {
        guint uid;
        GError *e = NULL;
        g_variant_get(params, "(u)", &uid);
        if (uid == G_MAXUINT32) {
            g_dbus_method_invocation_return_dbus_error(inv,
                "org.freedesktop.DBus.Error.InvalidArgs",
                "The UID value is invalid");
            return;
        }
        pw = getpwuid((uid_t) uid);
        if (!pw) goto no_home;
        if (!register_home_entry(self, pw, &e)) { g_dbus_method_invocation_return_gerror(inv, e); g_clear_error(&e); return; }
        return_home(self, inv, pw, FALSE); return;
    }
    if (g_str_equal(method, "ListHomes")) {
        GVariantBuilder b; GError *e=NULL; g_variant_builder_init(&b,G_VARIANT_TYPE("a(susussso)"));
        setpwent();
        while ((pw=getpwent()) != NULL) {
            if (!register_home_entry(self,pw,&e)) {
                endpwent(); g_variant_builder_clear(&b);
                g_dbus_method_invocation_return_gerror(inv,e); g_clear_error(&e); return;
            }
            HomeEntry *home = g_hash_table_lookup(self->homes_by_uid,
                                                  GUINT_TO_POINTER((guint) pw->pw_uid));
            g_variant_builder_add(&b,"(susussso)",pw->pw_name ? pw->pw_name : "",
                (guint32)pw->pw_uid,home_state(pw->pw_dir),(guint32)pw->pw_gid,pw->pw_gecos ? pw->pw_gecos : "",
                pw->pw_dir ? pw->pw_dir : "",rcl_nss_user_shell(pw),home->name_path);
        }
        endpwent(); g_dbus_method_invocation_return_value(inv,g_variant_new("(a(susussso))",&b)); return;
    }
    g_dbus_method_invocation_return_dbus_error(inv,"org.freedesktop.DBus.Error.UnknownMethod","Unknown Manager method"); return;
no_user:
    g_dbus_method_invocation_return_dbus_error(inv,"org.freedesktop.home1.NoSuchUser","No NSS account exists for the requested identity"); return;
no_home:
    g_dbus_method_invocation_return_dbus_error(inv,"org.freedesktop.home1.NoSuchHome","No NSS account exists for the requested identity");
}

static GVariant *get_property(GDBusConnection *c,const gchar *s,const gchar *o,const gchar *i,const gchar *p,GError **e,gpointer d) {
    (void)c;(void)s;(void)o;(void)i;(void)e;(void)d;
    if (g_str_equal(p,"AutoLogin")) return g_variant_new_array(G_VARIANT_TYPE("(sso)"),NULL,0);
    return NULL;
}
static void home_method_call(GDBusConnection *c,const gchar *s,const gchar *o,const gchar *i,const gchar *m,GVariant *p,GDBusMethodInvocation *inv,gpointer d) {
    (void)c;(void)s;(void)o;(void)i;(void)p;(void)d;
    if (g_str_equal(m,"Activate")||g_str_equal(m,"Deactivate")||g_str_equal(m,"Lock")||g_str_equal(m,"Unlock")||g_str_equal(m,"Resize"))
        g_dbus_method_invocation_return_dbus_error(inv,"org.freedesktop.home1.NotSupported","NSS-backed home objects do not have managed storage");
    else g_dbus_method_invocation_return_dbus_error(inv,"org.freedesktop.DBus.Error.UnknownMethod","Unknown Home method");
}

static GVariant *
home_record_property(uid_t uid, gboolean json, GError **error)
{
    if (!rcl_nss_lock_timeout(1000)) {
        g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                            "NSS is busy; retry the request");
        return NULL;
    }

    const struct passwd *user = getpwuid(uid);
    GVariant *value = NULL;
    if (user == NULL)
        g_dbus_error_set_dbus_error(error, "org.freedesktop.home1.NoSuchHome",
                                   "No NSS account exists for this home", NULL);
    else if (json) {
        g_autofree gchar *record = user_record_json(user);
        value = g_variant_new("(sb)", record, TRUE);
    } else {
        value = g_variant_new("(suusss)", user->pw_name ? user->pw_name : "",
                              (guint32) user->pw_uid, (guint32) user->pw_gid,
                              user->pw_gecos ? user->pw_gecos : "",
                              user->pw_dir ? user->pw_dir : "", rcl_nss_user_shell(user));
    }
    rcl_nss_unlock();
    return value;
}

static GVariant *home_get_property(GDBusConnection *c,const gchar *s,const gchar *o,const gchar *i,const gchar *p,GError **e,gpointer d) {
    HomeEntry *h=d; (void)c;(void)s;(void)o;(void)i;
    if (g_str_equal(p,"UserName")) return g_variant_new_string(h->name);
    if (g_str_equal(p,"UID")) return g_variant_new_uint32((guint32)h->uid);
    if (g_str_equal(p,"GID")) return g_variant_new_uint32((guint32)h->gid);
    if (g_str_equal(p,"RealName")) return g_variant_new_string(h->real_name);
    if (g_str_equal(p,"HomeDirectory")) return g_variant_new_string(h->home_directory);
    if (g_str_equal(p,"Shell")) return g_variant_new_string(h->shell);
    if (g_str_equal(p,"State")) return g_variant_new_string(home_state(h->home_directory));
    if (g_str_equal(p,"Service")) return g_variant_new_string("nss");
    if (g_str_equal(p, "UnixRecord"))
        return home_record_property(h->uid, FALSE, e);
    if (g_str_equal(p, "UserRecord"))
        return home_record_property(h->uid, TRUE, e);
    return NULL;
}
static void method_call(GDBusConnection *conn, const gchar *sender,
 const gchar *obj, const gchar *iface, const gchar *method, GVariant *params,
 GDBusMethodInvocation *inv, gpointer data) {
    guint32 caller_uid;
    const guint32 *lookup_uid = NULL;
    (void) obj;
    (void) iface;

    /* An empty name selects the account authenticated by the system bus. */
    if (g_str_equal(method, "GetHomeByName") || g_str_equal(method, "GetUserRecordByName")) {
        const gchar *name;
        g_variant_get(params, "(&s)", &name);
        if (*name == '\0') {
            if (sender == NULL) {
                g_dbus_method_invocation_return_error_literal(inv, G_DBUS_ERROR,
                    G_DBUS_ERROR_ACCESS_DENIED, "The caller has no system bus identity");
                return;
            }
            g_autoptr(GError) error = NULL;
            g_autoptr(GVariant) reply = g_dbus_connection_call_sync(conn,
                "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                "GetConnectionUnixUser", g_variant_new("(s)", sender),
                G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &error);
            if (reply == NULL) {
                g_dbus_method_invocation_return_gerror(inv, error);
                return;
            }
            g_variant_get(reply, "(u)", &caller_uid);
            lookup_uid = &caller_uid;
        }
        else if (!valid_user_name(name)) {
            g_dbus_method_invocation_return_dbus_error(inv,
                "org.freedesktop.DBus.Error.InvalidArgs",
                "The user name is invalid");
            return;
        }
    }
    if (!rcl_nss_lock_timeout(1000)) {
        g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR,
            G_DBUS_ERROR_FAILED, "NSS is busy; retry the request");
        return;
    }
    method_call_unlocked(method, params, lookup_uid, inv, data);
    rcl_nss_unlock();
}

static const GDBusInterfaceVTable manager_vtable={.method_call=method_call,.get_property=get_property};

RclHome *rcl_home_new(void) {
    RclHome *self=g_new0(RclHome,1); GError *e=NULL;
    self->node=g_dbus_node_info_new_for_xml(xml,&e);
    if (!self->node) { g_warning("Invalid home1 introspection data: %s",e->message); g_error_free(e); g_free(self); return NULL; }
    self->homes=g_ptr_array_new_with_free_func(home_entry_free);
    self->homes_by_uid=g_hash_table_new(g_direct_hash,g_direct_equal); return self;
}
void rcl_home_free(RclHome *self) {
    if (!self) return;
    if (self->connection) {
        if (self->registration_id) g_dbus_connection_unregister_object(self->connection,self->registration_id);
        for (guint i=0;i<self->homes->len;i++) {
            HomeEntry *h=g_ptr_array_index(self->homes,i);
            if (h->name_registration_id) g_dbus_connection_unregister_object(self->connection,h->name_registration_id);
            if (h->uid_registration_id) g_dbus_connection_unregister_object(self->connection,h->uid_registration_id);
        }
        g_object_unref(self->connection);
    }
    g_hash_table_unref(self->homes_by_uid); g_ptr_array_unref(self->homes); g_dbus_node_info_unref(self->node); g_free(self);
}
gboolean rcl_home_register(RclHome *self,GDBusConnection *connection,GError **error) {
    struct passwd *pw;
    g_return_val_if_fail(self!=NULL,FALSE); g_return_val_if_fail(G_IS_DBUS_CONNECTION(connection),FALSE);
    if (self->registration_id && self->connection == connection) return TRUE;

    /* A system-bus restart can give us a new connection. Drop registrations
     * tied to the old connection before registering on the replacement. */
    if (self->connection && self->connection != connection) {
        if (self->registration_id) {
            g_dbus_connection_unregister_object(self->connection, self->registration_id);
            self->registration_id = 0;
        }
        for (guint i = 0; i < self->homes->len; i++) {
            HomeEntry *h = g_ptr_array_index(self->homes, i);
            if (h->name_registration_id) {
                g_dbus_connection_unregister_object(self->connection, h->name_registration_id);
                h->name_registration_id = 0;
            }
            if (h->uid_registration_id) {
                g_dbus_connection_unregister_object(self->connection, h->uid_registration_id);
                h->uid_registration_id = 0;
            }
        }
        g_hash_table_remove_all(self->homes_by_uid);
        g_ptr_array_set_size(self->homes, 0);
        g_clear_object(&self->connection);
    }
    self->connection=g_object_ref(connection);
    self->registration_id=g_dbus_connection_register_object(connection,OBJECT_PATH,self->node->interfaces[0],&manager_vtable,self,NULL,error);
    if (!self->registration_id) { g_clear_object(&self->connection); return FALSE; }
    rcl_nss_lock();
    setpwent();
    while ((pw=getpwent())!=NULL) if (!register_home_entry(self,pw,error)) {
        endpwent(); rcl_nss_unlock(); g_dbus_connection_unregister_object(connection,self->registration_id); self->registration_id=0;
        for (guint i=0;i<self->homes->len;i++) {
            HomeEntry *h=g_ptr_array_index(self->homes,i);
            if (h->name_registration_id) {
                g_dbus_connection_unregister_object(connection,h->name_registration_id);
                h->name_registration_id=0;
            }
            if (h->uid_registration_id) {
                g_dbus_connection_unregister_object(connection,h->uid_registration_id);
                h->uid_registration_id=0;
            }
        }
        g_hash_table_remove_all(self->homes_by_uid); g_ptr_array_set_size(self->homes,0); g_clear_object(&self->connection); return FALSE;
    }
    endpwent(); rcl_nss_unlock(); return TRUE;
}
