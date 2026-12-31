import os
import re
import pytest
import subprocess
import pgpyt

# Needed to remove libasan before invoking PG binaries 
# within python process
os.environ.pop("LD_PRELOAD", None)
 
result = subprocess.run(
  ["pg_config", "--version"],
  capture_output=True,
  text=True,
  check=True,
)
PG_MAJOR_VERSION = int(result.stdout.split(' ')[1].split('.')[0])
EXTENSION_CONTROL_PATH = f"$system:{os.getcwd()}/build-{PG_MAJOR_VERSION}" + "" if PG_MAJOR_VERSION >= 18 else "/extension"
DYNAMIC_LIBRARY_PATH = f"$libdir:{os.getcwd()}/build-{PG_MAJOR_VERSION}"

def test_connection_options(create_pg) -> None:

    node = create_pg(
            "node1", 
            hostaddr='127.0.0.1', 
            conf={
                "extension_control_path": EXTENSION_CONTROL_PATH,
                "dynamic_library_path": DYNAMIC_LIBRARY_PATH,
                "session_preload_libraries": 'supautils',
            }
    )

  
    with node.log_contains(
            ['client backend FATAL:  time zone abbreviation "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX" is too long'], wait=1):
        with pytest.raises(pypyt.libpq.errors.LibpqError, match='FATAL:  time zone abbreviation'):
            node.sql_oneshot(query="SELECT ;", options="--timezone=XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX0")

    node.sql_oneshot(query="SELECT ;", options="--timezone=posix/America/Argentina/ComodRivadavia")


def test_policy_grant(create_pg) -> None:

    node = create_pg(
            "node2", 
            hostaddr='127.0.0.1', 
            conf={
                "extension_control_path": EXTENSION_CONTROL_PATH,
                "dynamic_library_path": DYNAMIC_LIBRARY_PATH,
                "supautils.policy_grants": "[]",
                "session_preload_libraries": 'supautils',
            }
    )
    with node.log_contains(
        [r"WARNING:  supautils.policy_grants: unexpected array"], wait=1
    ):
        node.sql_oneshot(query="SELECT ;")
