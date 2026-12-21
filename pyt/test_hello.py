import os
import re
import pytest
import subprocess
import libpq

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

def test_connection_options(create_pg) -> None:

    node = create_pg(
            "node1", 
            hostaddr='127.0.0.1', 
            conf={
                "extension_control_path": f"$system:/Users/aj/Repos/mono/external/repos/supabase/supautils/master/build-{PG_MAJOR_VERSION}" + "" if PG_MAJOR_VERSION >= 18 else "/extension", 
                "dynamic_library_path": f"$libdir:/Users/aj/Repos/mono/external/repos/supabase/supautils/master/build-{PG_MAJOR_VERSION}",
                "session_preload_libraries": 'supautils',
            }
    )

  
    with node.log_contains(
            ['client backend FATAL:  time zone abbreviation "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX" is too long'], wait=1):
        with pytest.raises(libpq.errors.LibpqError, match='FATAL:  time zone abbreviation'):
            node.sql_oneshot(query="SELECT ;", options="--timezone=XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX0")

    node.sql_oneshot(query="SELECT ;", options="--timezone=posix/America/Argentina/ComodRivadavia")


def test_policy_grant(create_pg) -> None:

    node = create_pg(
            "node2", 
            hostaddr='127.0.0.1', 
            conf={
                "extension_control_path": f"$system:/Users/aj/Repos/mono/external/repos/supabase/supautils/master/build-{PG_MAJOR_VERSION}/extension", 
                "dynamic_library_path": f"$libdir:/Users/aj/Repos/mono/external/repos/supabase/supautils/master/build-{PG_MAJOR_VERSION}",
                "supautils.policy_grants": "[]",
                "session_preload_libraries": 'supautils',
            }
    )
    with node.log_contains(
        [r"WARNING:  supautils.policy_grants: unexpected array"], wait=1
    ):
        node.sql_oneshot(query="SELECT ;")
