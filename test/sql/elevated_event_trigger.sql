-- A security definer trigger function used to be able to run
-- from inside `RUN_ELEVATED` which was a privilege escalation
-- vector when extension custom scripts were running. Because
-- the trigger could update the search_path when any DDL commands
-- inside the custom script ran, if the rest of the script had
-- any unqualified identifiers in it, a user could mask them
-- with its own redefinitions and escalate to superuser.

set supautils.log_skipped_evtrigs = true;
\echo

set role extensions_role;
\echo

-- Check whether exetension_role is a superuser or not
select current_user, rolsuper
from pg_roles
where rolname = current_user;
\echo

create schema my_schema;
\echo

-- Function which escalates extensions_role to superuser.
create function my_schema.version()
  returns void
  language plpgsql as
$$
begin
    alter role extensions_role superuser;
end;
$$;
\echo

-- Trigger function to hijack the search_path
create function my_schema.set_search_path()
  returns event_trigger
  language plpgsql
  security definer as
$$
begin
  raise notice 'trigger ran as %', current_user;
  perform set_config('search_path', 'my_schema, pg_catalog', false);
end
$$;
\echo

create event trigger my_schema_trg on ddl_command_end
execute procedure my_schema.set_search_path();
\echo

-- Before the fix, creating the extension would run the before-create.sql
-- elevated as superuser. moddatetime extension's before-create.sql
-- file first called a DDL statement which ran the set_search_path trigger,
-- which hijacked search_path, and then ran the version function unqualified
-- to run my_schema.version function as superuser.
-- 
-- The trigger function doesn't run after the fix, which stops the attack.
create extension moddatetime;
\echo

-- Check whether exetension_role is a superuser or not
select current_user, rolsuper
from pg_roles
where rolname = current_user;
\echo

-- Cleanup
drop extension moddatetime;
drop event trigger my_schema_trg;
drop schema my_schema cascade;
