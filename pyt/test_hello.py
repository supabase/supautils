import os

import pytest
import libpq

# Needed to remove libasan before invoking PG binaries 
# within python process
os.environ.pop("LD_PRELOAD", None)


def test_connection_options(create_pg) -> None:

    node1 = create_pg("node1", hostaddr='127.0.0.1')
    # TODO why doesnt it show error message?
    # with pytest.raises(libpq.errors.LibpqError, match="FATAL:  time zone abbreviation "):
    with pytest.raises(libpq.errors.LibpqError):
        node1.sql_oneshot(query=";", options="-c timezone=XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX0")

    with pytest.raises(libpq.errors.LibpqError):
        node1.sql_oneshot(query=";", options="-c timezone=posix/America/Argentina/ComodRivadavia")

    with pytest.raises(libpq.errors.LibpqError):
        node1.sql_oneshot(query=";", options="-c supautils.policy_grants='[]'")
