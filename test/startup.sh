# To test the timezone set in the startup packet we use the following
# because new failing connections can't be part of pg_regress based tests

set -euo pipefail

# The BUILD_DIR variable contains values like build-<version> so we
# strip the build- portion to recover the version.
pg_version="${BUILD_DIR#build-}"

