#include "privileged_extensions.h"

bool all_extensions_are_privileged(List       *objects,
                                   const char *privileged_extensions) {
  ListCell *lc;

  if (privileged_extensions == NULL) return false;

  foreach (lc, objects) {
    char *name = strVal(lfirst(lc));

    if (!is_extension_privileged(name, privileged_extensions)) {
      return false;
    }
  }

  return true;
}

bool is_extension_privileged(const char *extname,
                             const char *privileged_extensions) {
  if (privileged_extensions == NULL) return false;

  return is_string_in_comma_delimited_string(extname, privileged_extensions) &&
         is_extension_available(extname);
}

/*
 * Returns true if the extension is present in the pg_available_extensions
 * view, false otherwise. Only those extensions are present in this view
 * which have their control files on disk.
 *
 * Callers cannot be assumed to have sanitized search_path (create_extension()
 * does, but ALTER/DROP EXTENSION, FDW validation, and any future callers may
 * run with the caller's search_path). Qualify the operator and literal type so
 * a custom `=` ahead of pg_catalog cannot make an extension look available.
 */
bool is_extension_available(const char *extname) {
  int  ret;
  bool found = false;

  Assert(ActiveSnapshotSet());

  PushActiveSnapshot(GetTransactionSnapshot());

  if ((ret = SPI_connect()) != SPI_OK_CONNECT)
    elog(ERROR,
         "SPI_connect failed when getting avaialble extensions with error code "
         "%d",
         ret);

  StringInfoData sql;

  initStringInfo(&sql);
  appendStringInfo(&sql,
                   "select 1 from pg_catalog.pg_available_extensions "
                   "where name OPERATOR(pg_catalog.=) %s::pg_catalog.name",
                   quote_literal_cstr(extname));

  int rc = SPI_execute(sql.data, true, 1);

  if (rc != SPI_OK_SELECT) {
    elog(ERROR,
         "SPI_execute failed when getting avaialble extensions with error code "
         "%d",
         rc);
  }

  found = SPI_processed > 0;

  pfree(sql.data);

  if ((ret = SPI_finish()) != SPI_OK_FINISH)
    elog(ERROR,
         "SPI_finish failed when getting avaialble extensions with error code "
         "%d",
         ret);

  PopActiveSnapshot();

  return found;
}
