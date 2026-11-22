#pragma once

#include <glib.h>

typedef struct _RclMembershipDedup RclMembershipDedup;

RclMembershipDedup *rcl_membership_dedup_new(void);
void rcl_membership_dedup_free(RclMembershipDedup *dedup);

/* Returns TRUE only for the first occurrence of a user/group pair. */
gboolean rcl_membership_dedup_add(RclMembershipDedup *dedup,
                                  const gchar *user_name,
                                  const gchar *group_name);
