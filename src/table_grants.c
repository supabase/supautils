#include "table_grants.h"

#include "utils.h"

// The table a policy or trigger belongs to: all but the last element of the
// qualified object name.
static RangeVar *object_table(List *object) {
  List *table_name_list =
      list_truncate(list_copy(object), list_length(object) - 1);
  return makeRangeVarFromNameList(table_name_list);
}

static bool policy_granted(Oid relid, const table_grant_policy *policy) {
  return is_current_role_granted_table_policy(relid, policy->policy_grants,
                                              policy->total_policy_grants);
}

/*
 * CREATE POLICY / ALTER POLICY
 */
static bool create_or_alter_policy(RangeVar                 *table,
                                   const utility_hook_args  *args,
                                   const table_grant_policy *policy) {
  Oid relid;

  if (superuser()) {
    return false;
  }

  relid = RangeVarGetRelid(table, AccessExclusiveLock, false);
  if (!policy_granted(relid, policy)) {
    return false;
  }

  RUN_ELEVATED_REL_OWNER(relid, run_prev_utility_hook(args));

  return true;
}

/*
 * ALTER POLICY ... RENAME TO
 *
 * Parsed as a RenameStmt, not an AlterPolicyStmt, so it needs its own case.
 */
static bool rename_policy(RenameStmt *stmt, const utility_hook_args *args,
                          const table_grant_policy *policy) {
  if (stmt->renameType != OBJECT_POLICY) {
    return false;
  }

  return create_or_alter_policy(stmt->relation, args, policy);
}

/*
 * DROP POLICY
 */
static bool drop_policy(DropStmt *stmt, const utility_hook_args *args,
                        const table_grant_policy *policy) {
  Oid relid;
  if (superuser()) {
    return false;
  }

  // DROP POLICY always has one object.
  RangeVar *table =
      object_table(castNode(List, lfirst(list_head(stmt->objects))));

  relid = RangeVarGetRelid(table, AccessExclusiveLock, false);
  if (!policy_granted(relid, policy)) {
    return false;
  }

  RUN_ELEVATED_REL_OWNER(relid, run_prev_utility_hook(args));

  return true;
}

/*
 * DROP TRIGGER
 */
static bool drop_trigger(DropStmt *stmt, const utility_hook_args *args,
                         const table_grant_policy *policy) {
  Oid relid;
  if (superuser()) {
    return false;
  }

  // DROP TRIGGER always has one object.
  RangeVar *table =
      object_table(castNode(List, lfirst(list_head(stmt->objects))));

  if (!is_current_role_granted_table_drop_trigger(
          table, policy->drop_trigger_grants,
          policy->total_drop_trigger_grants)) {
    return false;
  }

  relid = RangeVarGetRelid(table, AccessShareLock, false);
  RUN_ELEVATED_REL_OWNER(relid, run_prev_utility_hook(args));

  return true;
}

/*
 * COMMENT ON POLICY
 */
static bool comment_on_policy(CommentStmt *stmt, const utility_hook_args *args,
                              const table_grant_policy *policy) {
  Oid relid;
  if (stmt->objtype != OBJECT_POLICY) {
    return false;
  }
  if (!IsTransactionState()) {
    return false;
  }
  if (superuser()) {
    return false;
  }

  RangeVar *table = object_table(castNode(List, stmt->object));

  relid = RangeVarGetRelid(table, AccessShareLock, false);
  if (!policy_granted(relid, policy)) {
    return false;
  }

  RUN_ELEVATED_REL_OWNER(relid, run_prev_utility_hook(args));

  return true;
}

bool handle_table_grant_stmt(Node *stmt, const utility_hook_args *args,
                             const table_grant_policy *policy) {
  switch (nodeTag(stmt)) {
  case T_CreatePolicyStmt:
    return create_or_alter_policy(((CreatePolicyStmt *)stmt)->table, args,
                                  policy);
  case T_AlterPolicyStmt:
    return create_or_alter_policy(((AlterPolicyStmt *)stmt)->table, args,
                                  policy);
  case T_RenameStmt: return rename_policy((RenameStmt *)stmt, args, policy);
  case T_DropStmt:
    switch (((DropStmt *)stmt)->removeType) {
    case OBJECT_POLICY : return drop_policy((DropStmt *)stmt, args, policy);
    case OBJECT_TRIGGER: return drop_trigger((DropStmt *)stmt, args, policy);
    default            : return false;
    }
  case T_CommentStmt:
    return comment_on_policy((CommentStmt *)stmt, args, policy);
  default: return false;
  }
}
