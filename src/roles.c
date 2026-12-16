#include "roles.h"

#include "utils.h"

#define EREPORT_RESERVED_MEMBERSHIP(name)                                      \
  ereport(ERROR,                                                               \
          (errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),                            \
           errmsg("\"%s\" role memberships are reserved, only superusers "     \
                  "can grant them",                                            \
                  name)))

#define EREPORT_RESERVED_ROLE(name)                                            \
  ereport(ERROR,                                                               \
          (errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),                            \
           errmsg("\"%s\" is a reserved role, only superusers can modify "     \
                  "it",                                                        \
                  name)))

bool is_reserved_role(const char *target, bool allow_configurable_roles,
                      const char *reserved_roles) {
  List     *reserved_roles_list;
  ListCell *role;

  if (target == NULL) return false;

  if (reserved_roles) {
    SplitIdentifierString(pstrdup(reserved_roles), ',', &reserved_roles_list);

    foreach (role, reserved_roles_list) {
      char *reserved_role        = (char *)lfirst(role);
      bool  is_configurable_role = remove_ending_wildcard(reserved_role);
      bool  should_modify_role =
          is_configurable_role && allow_configurable_roles;

      if (strcmp(target, reserved_role) == 0) {
        if (should_modify_role) {
          continue;
        } else {
          list_free(reserved_roles_list);
          return true;
        }
      }
    }
    list_free(reserved_roles_list);
  }

  return false;
}

static void confirm_reserved_memberships(const char *target,
                                         const char *reserved_memberships) {
  List     *reserved_memberships_list;
  ListCell *membership;

  if (target == NULL) return;

  if (reserved_memberships) {
    SplitIdentifierString(pstrdup(reserved_memberships), ',',
                          &reserved_memberships_list);

    foreach (membership, reserved_memberships_list) {
      char *reserved_membership = (char *)lfirst(membership);

      if (strcmp(target, reserved_membership) == 0) {
        list_free(reserved_memberships_list);
        EREPORT_RESERVED_MEMBERSHIP(reserved_membership);
      }
    }
    list_free(reserved_memberships_list);
  }
}

/*
 * ALTER ROLE <role> NOLOGIN NOINHERIT..
 */
static bool alter_role(AlterRoleStmt *stmt, const utility_hook_args *args,
                       const role_policy *policy) {
  ListCell *option_cell = NULL;

  if (!IsTransactionState()) {
    return false;
  }
  if (superuser()) {
    return false;
  }

  const char *role_name = rolespec_name_or_null(stmt->role);

  if (is_reserved_role(role_name, false, policy->reserved_roles))
    EREPORT_RESERVED_ROLE(role_name);

  if (!is_current_role_privileged(policy->privileged_role)) {
    return false;
  }

  if (is_role_privileged(role_name, policy->privileged_role)) {
    ereport(ERROR, (errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),
                    errmsg("permission denied to alter role"),
                    errdetail("Only superusers can alter privileged roles.")));
  }

  // Setting the superuser attribute is not allowed.
  foreach (option_cell, stmt->options) {
    DefElem *defel = lfirst_node(DefElem, option_cell);
    if (strcmp(defel->defname, "superuser") == 0) {
      ereport(ERROR, (errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),
                      errmsg("permission denied to alter role"),
                      errdetail("Only roles with the %s attribute may alter "
                                "roles with the %s attribute.",
                                "SUPERUSER", "SUPERUSER")));
    }
  }

  // Allow setting bypassrls & replication.
  RUN_ELEVATED(policy->superuser, run_prev_utility_hook(args));

  return true;
}

/*
 * ALTER ROLE <role> SET search_path TO ...
 */
static bool alter_role_set(AlterRoleSetStmt        *stmt,
                           const utility_hook_args *args,
                           const role_policy       *policy) {
  bool role_is_privileged = false;

  if (!IsTransactionState()) {
    return false;
  }
  if (superuser()) {
    return false;
  }

  role_is_privileged = is_current_role_privileged(policy->privileged_role);

  // ALTER ROLE ALL has no RoleSpec and PUBLIC is not a role: nothing for the
  // policy to check, core applies its own permission checks
  const char *role_name = rolespec_name_or_null(stmt->role);
  if (role_name == NULL) return false;

  if (is_reserved_role(role_name, role_is_privileged, policy->reserved_roles))
    EREPORT_RESERVED_ROLE(role_name);

  if (!role_is_privileged) {
    return false;
  }

  if (policy->privileged_role_allowed_configs == NULL) {
    return false;
  }
  if (!is_string_in_comma_delimited_string(
          ((VariableSetStmt *)stmt->setstmt)->name,
          policy->privileged_role_allowed_configs)) {
    return false;
  }

  RUN_ELEVATED(policy->superuser, run_prev_utility_hook(args));

  return true;
}

/*
 * CREATE ROLE
 */
static bool create_role(CreateRoleStmt *stmt, const utility_hook_args *args,
                        const role_policy *policy) {
  const char *role_to_create = stmt->role;
  List       *addroleto      = NIL;   /* roles to make this a member of */
  bool        hasrolemembers = false; /* has roles to be members of this role */
  ListCell   *option_cell;

  if (!IsTransactionState() || superuser()) {
    return false;
  }

  /* if role already exists, bypass the hook */
  if (role_exists(role_to_create)) {
#if !PG16_GTE
    // PG <= 15 runs its permission checks before the existence check, so
    // report the duplicate here for privileged callers
    if (is_current_role_privileged(policy->privileged_role))
      ereport(ERROR, (errcode(ERRCODE_DUPLICATE_OBJECT),
                      errmsg("role \"%s\" already exists", role_to_create)));
#endif
    return false;
  }

  /* CREATE ROLE <reserved_role> */
  if (is_reserved_role(role_to_create, false, policy->reserved_roles))
    EREPORT_RESERVED_ROLE(role_to_create);

  /* Check to see if there are any descriptions related to membership. */
  foreach (option_cell, stmt->options) {
    DefElem *defel = lfirst_node(DefElem, option_cell);
    if (strcmp(defel->defname, "addroleto") == 0)
      addroleto = (List *)defel->arg;

    if (strcmp(defel->defname, "rolemembers") == 0 ||
        strcmp(defel->defname, "adminmembers") == 0)
      hasrolemembers = true;

    // Setting the superuser attribute is not allowed.
    if (strcmp(defel->defname, "superuser") == 0 && defGetBoolean(defel)) {
      ereport(ERROR, (errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),
                      errmsg("permission denied to create role"),
                      errdetail("Only roles with the %s attribute may "
                                "create roles with the %s attribute.",
                                "SUPERUSER", "SUPERUSER")));
    }
  }

  /* CREATE ROLE <any_role> IN ROLE/GROUP <role_with_reserved_membership> */
  if (addroleto) {
    ListCell *role_cell;
    foreach (role_cell, addroleto) {
      RoleSpec   *rolemember = lfirst_node(RoleSpec, role_cell);
      const char *name       = rolespec_name_or_null(rolemember);
      confirm_reserved_memberships(name, policy->reserved_memberships);
#if !PG16_GTE
      // The statement might run as superuser below which would
      // make the newly created role a superuser. We check that
      // here to prevent privilege escalation.
      if (role_is_superuser(name)) {
        ereport(ERROR, (errcode(ERRCODE_INSUFFICIENT_PRIVILEGE),
                        errmsg("must be superuser to alter superusers")));
      }
#endif
    }
  }

#if !PG16_GTE
  // The elevated call below runs with these args, which point at a
  // private copy of the statement.
  utility_hook_args run_args = *args;

  // When the `create role ...` command runs elevated as superuser below,
  // core will resolve CURRENT_USER, CURRENT_ROLE, and SESSION_USER again,
  // which may not be the same users as those against which we ran our
  // checks. So, resolve these users now to avoid privilege escalation
  // attacks.
  //
  // The parse tree might run again as is if it was cached due to
  // cached pgpgsql statements or prepared statements. When that
  // happens we do not want our resolved CURRENT_USER, CURRENT_ROLE
  // or SESSION_USER users to be used again, so we copyObject and
  // update the resolved users on our private copy only. They copy
  // is also why we set readOnlyTree to false because we own the
  // copy and it's fine to modify it.
  PlannedStmt *pstmt_copy = copyObject(args->pstmt);
  run_args.pstmt          = pstmt_copy;
#  if PG14_GTE
  run_args.readOnlyTree = false;
#  endif
  CreateRoleStmt *stmt_copy = (CreateRoleStmt *)pstmt_copy->utilityStmt;
  foreach (option_cell, stmt_copy->options) {
    DefElem *defel = lfirst_node(DefElem, option_cell);
    if (strcmp(defel->defname, "addroleto") != 0 &&
        strcmp(defel->defname, "rolemembers") != 0 &&
        strcmp(defel->defname, "adminmembers") != 0)
      continue;

    ListCell *role_cell;
    foreach (role_cell, (List *)defel->arg) {
      RoleSpec *spec = lfirst_node(RoleSpec, role_cell);
      if (spec->roletype == ROLESPEC_CSTRING ||
          spec->roletype == ROLESPEC_PUBLIC)
        continue;
      spec->rolename = pstrdup(rolespec_name_or_null(spec));
      spec->roletype = ROLESPEC_CSTRING;
    }
  }
#endif

  /*
   * CREATE ROLE <role_with_reserved_membership> ROLE/ADMIN/USER <any_role>
   *
   * This is a contrived case because the "role_with_reserved_membership"
   * should already exist, but handle it anyway.
   */
  if (hasrolemembers)
    confirm_reserved_memberships(role_to_create, policy->reserved_memberships);

  // We don't want to switch to superuser on PG16+ because the
  // creating role is implicitly granted ADMIN on the new
  // role:
  // https://www.postgresql.org/docs/16/runtime-config-client.html#GUC-CREATEROLE-SELF-GRANT
  //
  // This ADMIN will be missing if we switch to superuser
  // since the creating role becomes the superuser.
  //
  // We also no longer need superuser to grant BYPASSRLS &
  // REPLICATION anyway.
#if PG16_GTE
  run_prev_utility_hook(args);
#else
  if (is_current_role_privileged(policy->privileged_role)) {
    // Allow `privileged_role` (in addition to superusers) to
    // set bypassrls & replication attributes.
    RUN_ELEVATED(policy->superuser, run_prev_utility_hook(&run_args));
  } else {
    run_prev_utility_hook(&run_args);
  }
#endif

  return true;
}

/*
 * DROP ROLE
 */
static void check_drop_role(DropRoleStmt *stmt, const role_policy *policy) {
  ListCell *item;

  if (!IsTransactionState() || superuser()) {
    return;
  }

  foreach (item, stmt->roles) {
    RoleSpec *role = lfirst_node(RoleSpec, item);

    /*
     * We check only for a named role being dropped; we ignore
     * the special values like PUBLIC, CURRENT_USER, and
     * SESSION_USER. We let Postgres throw its usual error messages
     * for those special values.
     */
    if (role->roletype != ROLESPEC_CSTRING) break;

    if (is_reserved_role(role->rolename, false, policy->reserved_roles))
      EREPORT_RESERVED_ROLE(role->rolename);
  }
}

/*
 * GRANT <role> and REVOKE <role>
 */
static void check_grant_role(GrantRoleStmt *stmt, const role_policy *policy) {
  ListCell *grantee_role_cell;
  ListCell *role_cell;
  bool      role_is_privileged = false;

  if (!IsTransactionState() || superuser()) {
    return;
  }

  /* GRANT <reserved_role> TO <role> */
  if (stmt->is_grant) {
    foreach (role_cell, stmt->granted_roles) {
      AccessPriv *priv = lfirst_node(AccessPriv, role_cell);
      confirm_reserved_memberships(priv->priv_name,
                                   policy->reserved_memberships);
    }
  }

  role_is_privileged = is_current_role_privileged(policy->privileged_role);

  /*
   * GRANT <role> TO <reserved_roles>
   * REVOKE <role> FROM <reserved_roles>
   */
  foreach (grantee_role_cell, stmt->grantee_roles) {
    RoleSpec   *spec      = lfirst_node(RoleSpec, grantee_role_cell);
    const char *role_name = rolespec_name_or_null(spec);
    // privileged_role can do GRANT <role> to <reserved_role>
    if (is_reserved_role(role_name, role_is_privileged, policy->reserved_roles))
      EREPORT_RESERVED_ROLE(role_name);
  }
}

#if PG16_GTE

/*
 * Starting from PG16, CREATEROLE is no longer enough to manage a role: the
 * ADMIN option on it is required. Roles created by the privileged role on
 * PG16+ get it implicitly, but the ones that were created before a major
 * version upgrade (or by a superuser) don't, which leaves the privileged role
 * unable to manage them.
 *
 * The functions below let the privileged role obtain the ADMIN option by
 * itself on the roles that are safe to hand over.
 */

/* GRANT .. WITH ADMIN OPTION / WITH ADMIN TRUE */
static bool grants_admin_option(const GrantRoleStmt *stmt) {
  ListCell *opt_cell;
  bool      admin = false;

  foreach (opt_cell, stmt->opt) {
    DefElem *opt = lfirst_node(DefElem, opt_cell);
    if (strcmp(opt->defname, "admin") == 0) admin = defGetBoolean(opt);
  }

  return admin;
}

/*
 * The role itself plus every role it's directly or indirectly a member of,
 * regardless of the INHERIT and SET options of the memberships.
 */
static List *role_and_its_memberships(Oid role_oid) {
  List     *roles = list_make1_oid(role_oid);
  ListCell *role_cell;

  // appending to the list while iterating it is safe, the new elements get
  // visited too
  foreach (role_cell, roles) {
    CatCList *memberships = SearchSysCacheList1(
        AUTHMEMMEMROLE, ObjectIdGetDatum(lfirst_oid(role_cell)));

    for (int i = 0; i < memberships->n_members; i++) {
      HeapTuple tuple = &memberships->members[i]->tuple;
      roles           = list_append_unique_oid(
          roles, ((Form_pg_auth_members)GETSTRUCT(tuple))->roleid);
    }

    ReleaseSysCacheList(memberships);
  }

  return roles;
}

/*
 * Whether the privileged role may get the ADMIN option on a role without
 * having it already.
 *
 * Having ADMIN on a role is as good as being that role, so this must be false
 * for any role that gives more power than the privileged role is meant to
 * have: reserved roles, predefined roles, and any role that is, or is a member
 * of, a superuser, the privileged role or a reserved membership.
 */
static bool can_self_grant_admin_on(const char *role_name, Oid role_oid,
                                    const role_policy *policy) {
  Oid       privileged_role_oid = role_oid_or_invalid(policy->privileged_role);
  List     *roles;
  ListCell *role_cell;
  bool      allowed = true;

  if (IsReservedName(role_name)) return false;

  if (is_reserved_role(role_name, false, policy->reserved_roles)) return false;

  roles = role_and_its_memberships(role_oid);

  foreach (role_cell, roles) {
    Oid member_of = lfirst_oid(role_cell);

    if (superuser_arg(member_of) || member_of == privileged_role_oid ||
        is_string_in_comma_delimited_string(GetUserNameFromId(member_of, true),
                                            policy->reserved_memberships)) {
      allowed = false;
      break;
    }
  }

  list_free(roles);

  return allowed;
}

/*
 * GRANT <role> TO <privileged_role> WITH ADMIN OPTION
 *
 * Done by the privileged role when it lacks the ADMIN option on <role>.
 */
static bool self_grant_admin(GrantRoleStmt *stmt, const utility_hook_args *args,
                             const role_policy *policy) {
  ListCell         *grantee_role_cell;
  ListCell         *role_cell;
  bool              lacks_admin = false;
  utility_hook_args elevated_args;
  GrantRoleStmt    *elevated_stmt;

  if (!IsTransactionState() || superuser()) {
    return false;
  }

  // GRANTED BY is left to core: the elevated role could grant on behalf of
  // anyone
  if (!stmt->is_grant || stmt->grantor != NULL || !grants_admin_option(stmt)) {
    return false;
  }

  if (!is_current_role_privileged(policy->privileged_role)) {
    return false;
  }

  // the ADMIN option can only go to roles that are already privileged
  foreach (grantee_role_cell, stmt->grantee_roles) {
    RoleSpec *spec = lfirst_node(RoleSpec, grantee_role_cell);
    if (!is_role_privileged(rolespec_name_or_null(spec),
                            policy->privileged_role))
      return false;
  }

  foreach (role_cell, stmt->granted_roles) {
    AccessPriv *priv     = lfirst_node(AccessPriv, role_cell);
    Oid         role_oid = role_oid_or_invalid(priv->priv_name);

    // let core fail with the usual error
    if (!OidIsValid(role_oid)) return false;

    if (!can_self_grant_admin_on(priv->priv_name, role_oid, policy))
      return false;

    if (!is_admin_of_role(GetUserId(), role_oid)) lacks_admin = true;
  }

  // when core would already allow the grant, let it do it so the privileged
  // role is recorded as the grantor
  if (!lacks_admin) return false;

  // CURRENT_USER, CURRENT_ROLE and SESSION_USER would resolve to the elevated
  // role, so pin the grantees to the roles that were checked above. This is
  // done on a copy since the statement can belong to a cached plan.
  elevated_args       = *args;
  elevated_args.pstmt = copyObject(args->pstmt);
  elevated_stmt       = (GrantRoleStmt *)elevated_args.pstmt->utilityStmt;

  foreach (grantee_role_cell, elevated_stmt->grantee_roles) {
    RoleSpec *spec = lfirst_node(RoleSpec, grantee_role_cell);
    spec->rolename = pstrdup(rolespec_name_or_null(spec));
    spec->roletype = ROLESPEC_CSTRING;
  }

  RUN_ELEVATED(policy->superuser, run_prev_utility_hook(&elevated_args));

  return true;
}

#else

// CREATEROLE is enough to manage roles before PG16
static bool self_grant_admin(GrantRoleStmt *stmt, const utility_hook_args *args,
                             const role_policy *policy) {
  (void)stmt;
  (void)args;
  (void)policy;
  return false;
}

#endif

/*
 * ALTER ROLE <role> RENAME TO
 */
static void check_rename_role(RenameStmt *stmt, const role_policy *policy) {
  if (!IsTransactionState() || superuser()) {
    return;
  }

  /* Make sure we only catch "ALTER ROLE <role> RENAME TO" */
  if (stmt->renameType != OBJECT_ROLE) return;

  if (is_reserved_role(stmt->subname, false, policy->reserved_roles))
    EREPORT_RESERVED_ROLE(stmt->subname);

  if (is_reserved_role(stmt->newname, false, policy->reserved_roles))
    EREPORT_RESERVED_ROLE(stmt->newname);
}

bool handle_role_stmt(Node *stmt, const utility_hook_args *args,
                      const role_policy *policy) {
  switch (nodeTag(stmt)) {
  case T_AlterRoleStmt: return alter_role((AlterRoleStmt *)stmt, args, policy);
  case T_AlterRoleSetStmt:
    return alter_role_set((AlterRoleSetStmt *)stmt, args, policy);
  case T_CreateRoleStmt:
    return create_role((CreateRoleStmt *)stmt, args, policy);
  case T_DropRoleStmt:
    check_drop_role((DropRoleStmt *)stmt, policy);
    return false;
  case T_GrantRoleStmt:
    check_grant_role((GrantRoleStmt *)stmt, policy);
    return self_grant_admin((GrantRoleStmt *)stmt, args, policy);
  case T_RenameStmt:
    check_rename_role((RenameStmt *)stmt, policy);
    return false;
  default: return false;
  }
}
