# To test the timezone set in the startup packet we use the following
# because new failing connections can't be part of pg_regress based tests

set -euo pipefail

# The BUILD_DIR variable contains values like build-<version> so we
# strip the build- portion to recover the version.
pg_version="${BUILD_DIR#build-}"

echo "TEST: invalid timezone in startup packet fails"

if output=$(
  xpg -v "$pg_version" psql "options='-c timezone=XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX0'" \
    -c "select 1" 2>&1
); then
  echo "Expected psql to fail" >&2
  exit 1
fi

if [[ $output != *'FATAL:  time zone abbreviation '* ]] ; then
  echo "Unexpected error output" >&2
  printf '%s\n' "$output" >&2
  exit 1
fi

echo "TEST: valid timezones should pass successfully"

if output=$(
  xpg -v "$pg_version" psql "options='-c timezone=posix/America/Argentina/ComodRivadavia'" \
    -c "select 1" 2>&1 >/dev/null
); then
  :
else
  status=$?
  printf '%s\n' "$output" >&2
  exit "$status"
fi

# A PGC_SIGHUP setting with an invalid value must not take the server down.
# The check hook reports the error and returns false, so a starting backend
# logs a WARNING and falls back to the boot default instead of a FATAL. This
# mirrors what happens on the fleet when a bad value reaches supautils.conf
# and the config is reloaded: new connections keep working.
echo "TEST: invalid supautils GUC value does not abort new connections"

if ! output=$(
  xpg -v "$pg_version" --options "-c supautils.policy_grants='[]'" \
    psql -c "select 1" 2>&1
); then
  echo "Expected the connection to succeed despite the invalid value" >&2
  printf '%s\n' "$output" >&2
  exit 1
fi

if [[ $output != *'WARNING:  supautils.policy_grants: unexpected array'* ]]; then
  echo "Expected a WARNING about the invalid value" >&2
  printf '%s\n' "$output" >&2
  exit 1
fi

# Test that we no longer allow setting supautils settings in the startup
# packet during a connection setup. Allowing supautils.* GUCs in the
# startup packet led to Postgres reverting them to their boot defaults
# and stripping supautils protections.
echo "TEST: supautils settings in the startup packet are rejected"

# We only test with one supautils GUC to save test time
if output=$(
  xpg -v "$pg_version" psql "options='-c supautils.reserved_roles='" \
    -c "select 1" 2>&1
); then
  echo "Expected psql to fail for supautils.reserved_roles in the startup packet" >&2
  exit 1
fi

if [[ $output != *'parameter "supautils.reserved_roles" cannot be set in the connection startup packet'* ]]; then
  echo "Unexpected error output" >&2
  printf '%s\n' "$output" >&2
  exit 1
fi

# We still allow PGC_USERSET GUCs to be set
echo "TEST: PGC_USERSET supautils settings are allowed in the startup packet"

if ! output=$(
  xpg -v "$pg_version" psql "options='-c supautils.log_skipped_evtrigs=true'" \
    -c "show supautils.log_skipped_evtrigs" 2>&1
); then
  echo "Expected psql to succeed for supautils.log_skipped_evtrigs" >&2
  printf '%s\n' "$output" >&2
  exit 1
fi

if [[ $output != *'on'* ]]; then
  echo "Expected supautils.log_skipped_evtrigs to be on" >&2
  printf '%s\n' "$output" >&2
  exit 1
fi
