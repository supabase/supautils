-- check json validation works
alter system set supautils.drop_trigger_grants to '';
alter system set supautils.drop_trigger_grants to '[]';
alter system set supautils.drop_trigger_grants to '1';
alter system set supautils.drop_trigger_grants to '"foo"';
alter system set supautils.drop_trigger_grants to '{"my_role": {}}';
alter system set supautils.drop_trigger_grants to '{"my_role": 1}';
alter system set supautils.drop_trigger_grants to '{"my_role": "foo"}';
\echo

-- check valid values are accepted
alter system set supautils.drop_trigger_grants to '{}';
alter system set supautils.drop_trigger_grants to '{ "my_role": [] }';
alter system set supautils.drop_trigger_grants to '{ "my_role": ["public.not_my_table", "public.also_not_my_table"] }';
\echo

-- Upto 100 grants can be set successfully
select '{' || string_agg(format('"ext_%s":[]', i), ',') || '}' as grants
from generate_series(1, 100) i \gset
\echo

alter system set supautils.drop_trigger_grants to :'grants';
\echo

-- More than 100 raise an error instead
select '{' || string_agg(format('"ext_%s":[]', i), ',') || '}' as grants
from generate_series(1, 101) i \gset
\echo

alter system set supautils.drop_trigger_grants to :'grants';
\echo

-- Upto 100 table grants can be set successfully
select '{"ext":[' || string_agg(format('"public.table_%s"', i), ',') || ']}' as grants
from generate_series(1, 100) i \gset
\echo

alter system set supautils.drop_trigger_grants to :'grants';
\echo

-- More than 100 raise an error instead
select '{"ext":[' || string_agg(format('"public.table_%s"', i), ',') || ']}' as grants
from generate_series(1, 101) i \gset
\echo

alter system set supautils.drop_trigger_grants to :'grants';
\echo

-- alter system runs the check hook in this backend but never the assign hook,
-- so a rejected value must leave the grants loaded at startup untouched:
-- show still prints the startup value and
-- privileged_role keeps its allow_drop_triggers.my_table grant from init.conf
create schema allow_drop_triggers;
create table allow_drop_triggers.my_table ();
create function allow_drop_triggers.f() returns trigger as 'begin return null; end' language plpgsql;
create trigger tr after insert on allow_drop_triggers.my_table execute function allow_drop_triggers.f();
grant usage on schema allow_drop_triggers to privileged_role;
alter system set supautils.drop_trigger_grants to '{"privileged_role": 1}';
show supautils.drop_trigger_grants;
set role privileged_role;
drop trigger tr on allow_drop_triggers.my_table;
reset role;
drop table allow_drop_triggers.my_table;
drop function allow_drop_triggers.f();
drop schema allow_drop_triggers;
\echo

-- a value rejected halfway (grants_role parsed, oops fails) must not leave
-- partial entries behind for a later accepted value to build on.
-- no reload on purpose: alter system writes the file and runs only the check
-- hook, so grants_role must still have no grants and the drop trigger on
-- my_table is denied
create schema allow_drop_triggers;
create table allow_drop_triggers.my_table ();
create table allow_drop_triggers.other_table ();
create function allow_drop_triggers.f() returns trigger as 'begin return null; end' language plpgsql;
create trigger tr after insert on allow_drop_triggers.my_table execute function allow_drop_triggers.f();
create role grants_role;
grant usage on schema allow_drop_triggers to grants_role;
alter system set supautils.drop_trigger_grants to '{"grants_role": ["allow_drop_triggers.my_table"], "oops": 1}';
alter system set supautils.drop_trigger_grants to '{"grants_role": ["allow_drop_triggers.other_table"]}';
set role grants_role;
drop trigger tr on allow_drop_triggers.my_table;
reset role;
drop table allow_drop_triggers.my_table, allow_drop_triggers.other_table;
drop function allow_drop_triggers.f();
drop schema allow_drop_triggers;
drop role grants_role;
alter system reset supautils.drop_trigger_grants;
\echo

-- a slot left half parsed by a rejected value must not keep its table count:
-- after a value with too many tables is rejected, a valid value for the same
-- role must be accepted
select '{"stale_role":[' || string_agg(format('"public.table_%s"', i), ',') || ']}' as grants
from generate_series(1, 101) i \gset
\echo

alter system set supautils.drop_trigger_grants to :'grants';
alter system set supautils.drop_trigger_grants to '{"stale_role": ["public.table_1"]}';
alter system reset supautils.drop_trigger_grants;
\echo

-- this is the only test which reloads the config, so this is where the assign
-- hook actually runs. once pg_reload_conf is done the new value should be in
-- effect: show prints it, grants_role can drop the trigger on other_table but not
-- on my_table. at the end we reset and reload again so that the tests after
-- this one get the startup grants back
create schema allow_drop_triggers;
create table allow_drop_triggers.my_table ();
create table allow_drop_triggers.other_table ();
create function allow_drop_triggers.f() returns trigger as 'begin return null; end' language plpgsql;
create trigger tr after insert on allow_drop_triggers.my_table execute function allow_drop_triggers.f();
create trigger tr after insert on allow_drop_triggers.other_table execute function allow_drop_triggers.f();
create role grants_role;
grant usage on schema allow_drop_triggers to grants_role;
alter system set supautils.drop_trigger_grants to '{"grants_role": ["allow_drop_triggers.other_table"]}';
select pg_reload_conf();
select pg_sleep(1);
show supautils.drop_trigger_grants;
set role grants_role;
drop trigger tr on allow_drop_triggers.other_table;
drop trigger tr on allow_drop_triggers.my_table;
reset role;
drop table allow_drop_triggers.my_table, allow_drop_triggers.other_table;
drop function allow_drop_triggers.f();
drop schema allow_drop_triggers;
drop role grants_role;
alter system reset supautils.drop_trigger_grants;
select pg_reload_conf();
select pg_sleep(1);
show supautils.drop_trigger_grants;
\echo

-- no lock is left on a table the caller is not granted: neither by a role
-- with no grants nor by a grantee naming a table outside its list
create table public.locked_table ();
set role testme;
begin;
drop trigger if exists nope on public.locked_table;
select mode from pg_locks where relation = 'public.locked_table'::regclass and pid = pg_backend_pid();
rollback;
reset role;
set role privileged_role;
begin;
drop trigger if exists nope on public.locked_table;
select mode from pg_locks where relation = 'public.locked_table'::regclass and pid = pg_backend_pid();
rollback;
reset role;
drop table public.locked_table;
\echo
