#include "pg_prelude.h"

#include "policy_grants.h"
#include "utils.h"

// Avoid writing past the bounds of the pgs array
#define PGS_BOUNDS_CHECK                                                       \
  do {                                                                         \
    if (parse->total_pgs >= MAX_POLICY_GRANTS) {                               \
      parse->state     = JPG_TOO_MANY_POLICY_GRANTS;                           \
      parse->error_msg = "too many policy grants specified";                   \
      JSON_ACTION_RETURN;                                                      \
    }                                                                          \
  } while (0)

// Avoid writing past the bounds of the table_names array
#define TABLES_BOUNDS_CHECK                                                    \
  do {                                                                         \
    if (x->total_tables >= MAX_POLICY_GRANT_TABLES) {                          \
      parse->state     = JPG_TOO_MANY_POLICY_GRANT_TABLES;                     \
      parse->error_msg = "too many policy grant tables specified";             \
      JSON_ACTION_RETURN;                                                      \
    }                                                                          \
  } while (0)

static JSON_ACTION_RETURN_TYPE json_array_start(void *state) {
  json_policy_grants_parse_state *parse = state;

  switch (parse->state) {
  case JPG_EXPECT_TABLES_START: parse->state = JPG_EXPECT_TABLE; break;

  case JPG_EXPECT_TOPLEVEL_START:
    parse->state     = JPG_UNEXPECTED_ARRAY;
    parse->error_msg = "unexpected array";
    break;

  case JPG_EXPECT_TABLE:
    parse->state     = JPG_UNEXPECTED_ARRAY;
    parse->error_msg = "unexpected array";
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE json_array_end(void *state) {
  json_policy_grants_parse_state *parse = state;

  switch (parse->state) {
  case JPG_EXPECT_TABLE:
    parse->state = JPG_EXPECT_TOPLEVEL_FIELD;
    parse->total_pgs++;
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE json_object_start(void *state) {
  json_policy_grants_parse_state *parse = state;

  switch (parse->state) {
  case JPG_EXPECT_TOPLEVEL_START:
    parse->state = JPG_EXPECT_TOPLEVEL_FIELD;
    break;

  case JPG_EXPECT_TABLES_START:
    parse->error_msg = "unexpected object for tables, expected an array";
    parse->state     = JPG_UNEXPECTED_OBJECT;
    break;

  case JPG_EXPECT_TABLE:
    parse->error_msg = "unexpected object for table, expected a string";
    parse->state     = JPG_UNEXPECTED_OBJECT;
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE
json_object_field_start(void *state, char *fname,
                        __attribute__((unused)) bool isnull) {
  json_policy_grants_parse_state *parse = state;

  switch (parse->state) {
  case JPG_EXPECT_TOPLEVEL_FIELD: {
    PGS_BOUNDS_CHECK;
    policy_grants *x = &parse->pgs[parse->total_pgs];
    x->role_name     = MemoryContextStrdup(TopMemoryContext, fname);
    parse->state     = JPG_EXPECT_TABLES_START;
    break;
  }

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE json_scalar(void *state, char *token,
                                           JsonTokenType tokentype) {
  json_policy_grants_parse_state *parse = state;

  switch (parse->state) {
  case JPG_EXPECT_TABLE:
    if (tokentype == JSON_TOKEN_STRING) {
      PGS_BOUNDS_CHECK;
      policy_grants *x = &parse->pgs[parse->total_pgs];

      TABLES_BOUNDS_CHECK;
      x->table_names[x->total_tables] =
          MemoryContextStrdup(TopMemoryContext, token);
      x->total_tables++;
    } else {
      parse->state     = JPG_UNEXPECTED_TABLE_VALUE;
      parse->error_msg = "unexpected table value, expected a string";
    }
    break;

  case JPG_EXPECT_TOPLEVEL_START:
    parse->state     = JPG_UNEXPECTED_SCALAR;
    parse->error_msg = "unexpected scalar, expected an object";
    break;

  case JPG_EXPECT_TABLES_START:
    parse->state     = JPG_UNEXPECTED_SCALAR;
    parse->error_msg = "unexpected scalar, expected an array";
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

json_policy_grants_parse_state parse_policy_grants(const char    *str,
                                                   policy_grants *pgs) {
  JsonLexContext    *lex;
  JsonParseErrorType json_error;
  JsonSemAction      sem;

  json_policy_grants_parse_state state = {JPG_EXPECT_TOPLEVEL_START, NULL, 0,
                                          pgs};

  lex = NEW_JSON_LEX_CONTEXT_CSTRING_LEN(pstrdup(str), strlen(str), PG_UTF8,
                                         true);

  sem.semstate            = &state;
  sem.object_start        = json_object_start;
  sem.object_end          = NULL;
  sem.array_start         = json_array_start;
  sem.array_end           = json_array_end;
  sem.object_field_start  = json_object_field_start;
  sem.object_field_end    = NULL;
  sem.array_element_start = NULL;
  sem.array_element_end   = NULL;
  sem.scalar              = json_scalar;

  json_error = pg_parse_json(lex, &sem);

  if (json_error != JSON_SUCCESS) state.error_msg = "invalid json";

  return state;
}

Oid granted_policy_table(const RangeVar *table, const policy_grants *pgs,
                         const size_t total_pgs) {
  char *current_role_name = GetUserNameFromId(GetUserId(), false);
  Oid   relid             = InvalidOid;

  for (size_t i = 0; i < total_pgs; i++) {
    const policy_grants *pg = &pgs[i];

    if (strcmp(pg->role_name, current_role_name) != 0) {
      continue;
    }

    // Resolve the target only once the caller is a configured grantee, so a
    // role with no grants causes no catalog lookup. No lock: the oid is only
    // compared against the grant list, and the elevated statement takes the
    // lock core needs, as it would for the owner.
    if (!OidIsValid(relid)) {
      relid = RangeVarGetRelid(table, NoLock, true);
      if (!OidIsValid(relid)) {
        return InvalidOid;
      }
    }

    if (is_table_in_grant_list(pg->table_names, pg->total_tables, relid)) {
      return relid;
    }
  }

  return InvalidOid;
}
