#include "pg_prelude.h"

#include "drop_trigger_grants.h"
#include "utils.h"

// Avoid writing past the bounds of the dtgs array
#define DTGS_BOUNDS_CHECK                                                      \
  do {                                                                         \
    if (parse->total_dtgs >= MAX_DROP_TRIGGER_GRANTS) {                        \
      parse->state     = JDTG_TOO_MANY_DROP_TRIGGER_GRANTS;                    \
      parse->error_msg = "too many drop trigger grants specified";             \
      JSON_ACTION_RETURN;                                                      \
    }                                                                          \
  } while (0)

// Avoid writing past the bounds of the table_names array
#define TABLES_BOUNDS_CHECK                                                    \
  do {                                                                         \
    if (x->total_tables >= MAX_DROP_TRIGGER_GRANT_TABLES) {                    \
      parse->state     = JDTG_TOO_MANY_DROP_TRIGGER_GRANT_TABLES;              \
      parse->error_msg = "too many drop trigger grant tables specified";       \
      JSON_ACTION_RETURN;                                                      \
    }                                                                          \
  } while (0)

static JSON_ACTION_RETURN_TYPE json_array_start(void *state) {
  json_drop_trigger_grants_parse_state *parse = state;

  switch (parse->state) {
  case JDTG_EXPECT_TABLES_START: parse->state = JDTG_EXPECT_TABLE; break;

  case JDTG_EXPECT_TOPLEVEL_START:
    parse->state     = JDTG_UNEXPECTED_ARRAY;
    parse->error_msg = "unexpected array";
    break;

  case JDTG_EXPECT_TABLE:
    parse->state     = JDTG_UNEXPECTED_ARRAY;
    parse->error_msg = "unexpected array";
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE json_array_end(void *state) {
  json_drop_trigger_grants_parse_state *parse = state;

  switch (parse->state) {
  case JDTG_EXPECT_TABLE:
    parse->state = JDTG_EXPECT_TOPLEVEL_FIELD;
    parse->total_dtgs++;
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE json_object_start(void *state) {
  json_drop_trigger_grants_parse_state *parse = state;

  switch (parse->state) {
  case JDTG_EXPECT_TOPLEVEL_START:
    parse->state = JDTG_EXPECT_TOPLEVEL_FIELD;
    break;

  case JDTG_EXPECT_TABLES_START:
    parse->error_msg = "unexpected object for tables, expected an array";
    parse->state     = JDTG_UNEXPECTED_OBJECT;
    break;

  case JDTG_EXPECT_TABLE:
    parse->error_msg = "unexpected object for table, expected a string";
    parse->state     = JDTG_UNEXPECTED_OBJECT;
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE
json_object_field_start(void *state, char *fname,
                        __attribute__((unused)) bool isnull) {
  json_drop_trigger_grants_parse_state *parse = state;

  switch (parse->state) {
  case JDTG_EXPECT_TOPLEVEL_FIELD: {
    DTGS_BOUNDS_CHECK;
    drop_trigger_grants *x = &parse->dtgs[parse->total_dtgs];
    x->role_name           = MemoryContextStrdup(TopMemoryContext, fname);
    parse->state           = JDTG_EXPECT_TABLES_START;
    break;
  }

  default: break;
  }
  JSON_ACTION_RETURN;
}

static JSON_ACTION_RETURN_TYPE json_scalar(void *state, char *token,
                                           JsonTokenType tokentype) {
  json_drop_trigger_grants_parse_state *parse = state;

  switch (parse->state) {
  case JDTG_EXPECT_TABLE:
    if (tokentype == JSON_TOKEN_STRING) {
      DTGS_BOUNDS_CHECK;
      drop_trigger_grants *x = &parse->dtgs[parse->total_dtgs];
      TABLES_BOUNDS_CHECK;
      x->table_names[x->total_tables] =
          MemoryContextStrdup(TopMemoryContext, token);
      x->total_tables++;
    } else {
      parse->state     = JDTG_UNEXPECTED_TABLE_VALUE;
      parse->error_msg = "unexpected table value, expected a string";
    }
    break;

  case JDTG_EXPECT_TOPLEVEL_START:
    parse->state     = JDTG_UNEXPECTED_SCALAR;
    parse->error_msg = "unexpected scalar, expected an object";
    break;

  case JDTG_EXPECT_TABLES_START:
    parse->state     = JDTG_UNEXPECTED_SCALAR;
    parse->error_msg = "unexpected scalar, expected an array";
    break;

  default: break;
  }
  JSON_ACTION_RETURN;
}

json_drop_trigger_grants_parse_state
parse_drop_trigger_grants(const char *str, drop_trigger_grants *dtgs) {
  JsonLexContext    *lex;
  JsonParseErrorType json_error;
  JsonSemAction      sem;

  json_drop_trigger_grants_parse_state state = {JDTG_EXPECT_TOPLEVEL_START,
                                                NULL, 0, dtgs};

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

Oid granted_drop_trigger_table(const RangeVar            *table,
                               const drop_trigger_grants *dtgs,
                               const size_t               total_dtgs) {
  char *current_role_name = GetUserNameFromId(GetUserId(), false);
  Oid   relid             = InvalidOid;

  for (size_t i = 0; i < total_dtgs; i++) {
    const drop_trigger_grants *dtg = &dtgs[i];

    if (strcmp(dtg->role_name, current_role_name) != 0) {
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

    if (is_table_in_grant_list(dtg->table_names, dtg->total_tables, relid)) {
      return relid;
    }
  }

  return InvalidOid;
}
