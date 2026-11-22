#include "rcl-membership-dedup.h"

#include <string.h>

struct _RclMembershipDedup {
    GHashTable *pairs;
};

RclMembershipDedup *
rcl_membership_dedup_new(void)
{
    RclMembershipDedup *dedup = g_new0(RclMembershipDedup, 1);
    dedup->pairs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    return dedup;
}

void
rcl_membership_dedup_free(RclMembershipDedup *dedup)
{
    if (dedup == NULL)
        return;
    g_hash_table_unref(dedup->pairs);
    g_free(dedup);
}

gboolean
rcl_membership_dedup_add(RclMembershipDedup *dedup,
                         const gchar *user_name,
                         const gchar *group_name)
{
    gchar *key;

    g_return_val_if_fail(dedup != NULL, FALSE);
    g_return_val_if_fail(user_name != NULL, FALSE);
    g_return_val_if_fail(group_name != NULL, FALSE);

    /* Length-prefixing avoids collisions if names contain separators. */
    key = g_strdup_printf("%" G_GSIZE_FORMAT ":%s%s",
                          strlen(user_name), user_name, group_name);
    if (g_hash_table_contains(dedup->pairs, key)) {
        g_free(key);
        return FALSE;
    }
    g_hash_table_add(dedup->pairs, key);
    return TRUE;
}
