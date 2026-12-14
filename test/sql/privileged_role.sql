-- non-superuser privileged role
set role privileged_role;
\echo

-- can set privileged_role_allowed_configs
set session_replication_role to 'replica';
begin;
  set local session_replication_role to 'origin';
commit;
reset session_replication_role;
\echo

-- non-superuser non-privileged role cannot set privileged_role_allowed_configs
set role rolecreator;

set session_replication_role to 'replica';
begin;
  set local session_replication_role to 'origin';
commit;
reset session_replication_role;

set role privileged_role;
\echo

-- superuser can set privileged_role_allowed_configs
set role postgres;

set session_replication_role to 'replica';
begin;
  set local session_replication_role to 'origin';
commit;
reset session_replication_role;

set role privileged_role;
\echo

-- can set privileged_role_allowed_configs for a role
create role r;
alter role r set session_replication_role to 'replica';
drop role r;
\echo

-- can manage bypassrls role attribute
create role r bypassrls;
select rolbypassrls from pg_roles where rolname = 'r';
alter role r nobypassrls;
select rolbypassrls from pg_roles where rolname = 'r';
alter role r bypassrls;
select rolbypassrls from pg_roles where rolname = 'r';
drop role r;
\echo

-- can manage replication role attribute
create role r replication;
select rolreplication from pg_roles where rolname = 'r';
alter role r noreplication;
select rolreplication from pg_roles where rolname = 'r';
alter role r replication;
select rolreplication from pg_roles where rolname = 'r';

drop role r;
\echo

-- duplicate create role reports "already exists", not a superuser permission error
create role r;
create role r bypassrls;
create role r replication;
create role anon bypassrls;
drop role r;
\echo

-- can manage foreign data wrappers
create extension postgres_fdw;
create foreign data wrapper new_fdw
  handler postgres_fdw_handler
  validator postgres_fdw_validator;

drop extension postgres_fdw cascade;
\echo

-- superuser can manage bypassrls role attribute
set role postgres;

create role r bypassrls;
select rolbypassrls from pg_roles where rolname = 'r';
alter role r nobypassrls;
select rolbypassrls from pg_roles where rolname = 'r';
alter role r bypassrls;
select rolbypassrls from pg_roles where rolname = 'r';
drop role r;

set role privileged_role;
\echo

-- regression: https://github.com/supabase/supautils/issues/34
create role tmp;
alter role tmp;
\echo

-- privileged_role can modify reserved roles GUCs
set role privileged_role;
alter role authenticator set search_path to public;
alter role authenticator set statement_timeout = '15s';
\echo

-- privileged_role can set wildcard privileged_role_allowed_configs
alter role authenticator set pgrst.db_plan_enabled to true;
alter role authenticator set pgrst.db_prepared_statements to false;
alter role authenticator set other.nested.foo to true;
alter role authenticator set other.nested.bar to true;
\echo

-- privileged_role cannot drop, rename or nologin reserved role
drop role authenticator;
alter role authenticator rename to authorized;
alter role authenticator nologin;
\echo

-- privileged_role can create nosuperuser
create role r nosuperuser;

drop role r;
\echo

-- privileged_role cannot create superuser or alter [no]superuser
create role r superuser;
create role r;
alter role r superuser;
alter role r nosuperuser;
\echo

-- current_role and current_user doesn't result in a crash
alter role current_role;
alter role current_user;
\echo

drop role r;
\echo

-- privileged_role can manage publications
create publication p for all tables;
drop publication p;
-- not testing `create publication ... for tables in schema ...` because it's PG15+
\echo

-- privileged_role can manage policies on tables in allowlist
set role postgres;
create schema allow_policies;
create table allow_policies.my_table ();
grant usage on schema allow_policies to privileged_role;
set role privileged_role;
create policy p on allow_policies.my_table for select using (true);
alter policy p on allow_policies.my_table using (false);
alter policy p on allow_policies.my_table rename to p_renamed;
select policyname from pg_policies where schemaname = 'allow_policies';
comment on policy p_renamed on allow_policies.my_table is 'a comment';
drop policy p_renamed on allow_policies.my_table;

set role postgres;
drop schema allow_policies cascade;
set role privileged_role;
\echo

-- privileged_role policy checks do not lock unrelated tables in the allowlist
set role postgres;
create schema allow_policies;
create table allow_policies.my_table ();
create schema allow_policies_other;
create table allow_policies_other.other_table ();
grant usage on schema allow_policies to privileged_role;
grant usage on schema allow_policies_other to privileged_role;
set role privileged_role;
begin;
create policy p on allow_policies.my_table for select using (true);
-- allow_policies_other.other_table is in the allowlist but is not the policy
-- target; the allowlist scan must not take an ACCESS EXCLUSIVE lock on it
do $$
declare n int;
begin
  select count(*) into n from pg_locks
    where relation = 'allow_policies_other.other_table'::regclass
      and mode = 'AccessExclusiveLock';
  raise notice 'unrelated ACCESS EXCLUSIVE locks: %', n;
end $$;
drop policy p on allow_policies.my_table;
commit;
set role postgres;
drop schema allow_policies cascade;
drop schema allow_policies_other cascade;
set role privileged_role;
\echo

-- privileged_role cannot manage policies on tables not in allowlist
set role postgres;
create schema deny_policies;
create table deny_policies.my_table ();
create policy p1 on deny_policies.my_table for select using (true);
grant usage on schema deny_policies to privileged_role;
set role privileged_role;
create policy p2 on deny_policies.my_table for select using (true);
alter policy p1 on deny_policies.my_table using (false);
alter policy p1 on deny_policies.my_table rename to p1_renamed;
comment on policy p1 on deny_policies.my_table is 'a comment';
drop policy p1 on deny_policies.my_table;

set role postgres;
drop schema deny_policies cascade;
set role privileged_role;
\echo

-- privileged_role can drop triggers on tables in allowlist
set role postgres;
create schema allow_drop_triggers;
create table allow_drop_triggers.my_table ();
create function allow_drop_triggers.f() returns trigger as 'begin return null; end' language plpgsql;
create trigger tr after insert on allow_drop_triggers.my_table execute function allow_drop_triggers.f();
grant usage on schema allow_drop_triggers to privileged_role;
set role privileged_role;
drop trigger tr on allow_drop_triggers.my_table;

set role postgres;
drop schema allow_drop_triggers cascade;
set role privileged_role;
\echo

-- privileged_role cannot drop triggers on tables not in allowlist
set role postgres;
create schema deny_drop_triggers;
create table deny_drop_triggers.my_table ();
create function deny_drop_triggers.f() returns trigger as 'begin return null; end' language plpgsql;
create trigger tr after insert on deny_drop_triggers.my_table execute function deny_drop_triggers.f();
grant usage on schema deny_drop_triggers to privileged_role;
set role privileged_role;
drop trigger tr on deny_drop_triggers.my_table;

set role postgres;
drop schema deny_drop_triggers cascade;
set role privileged_role;
\echo

-- regression: is_switched_to_superuser is restored when an exception is thrown
-- case 1: alter role
do $$
begin
  create role r;
  alter role r valid until 'invalid timestamp';
exception
  when others then
    raise notice '%: %', sqlstate, sqlerrm;
    null;
end $$;
-- if is_switched_to_superuser is not restored, role switching won't happen here
-- and publication creation would fail
create publication p for all tables;
drop publication p;

-- case 2: alter role set
do $$
begin
  create role r;
  alter role r set session_replication_role = 'invalid value';
exception
  when others then
    raise notice '%: %', sqlstate, sqlerrm;
    null;
end $$;
-- if is_switched_to_superuser is not restored, role switching won't happen here
-- and publication creation would fail
create publication p for all tables;
drop publication p;

-- case 3: create role
do $$
begin
  create role r valid until 'invalid timestamp';
exception
  when others then
    raise notice '%: %', sqlstate, sqlerrm;
    null;
end $$;
-- if is_switched_to_superuser is not restored, role switching won't happen here
-- and publication creation would fail
create publication p for all tables;
drop publication p;

-- case 4: create extension
do $$
begin
  create extension hstore version 'nonexistent';
exception
  when others then
    raise notice '%: %', sqlstate, sqlerrm;
    null;
end $$;
-- if is_switched_to_superuser is not restored, role switching won't happen here
-- and publication creation would fail
create publication p for all tables;
drop publication p;

-- case 5: alter publication
do $$
begin
  create publication p;
  alter publication p add table missing_table;
exception
  when others then
    raise notice '%: %', sqlstate, sqlerrm;
    null;
end $$;
-- if is_switched_to_superuser is not restored, role switching won't happen here
-- and publication creation would fail
create publication p for all tables;
drop publication p;
\echo

-- case 6: a successful alter publication also restores the role
set role postgres;
create table pub_table ();
set role privileged_role;
create publication p;
alter publication p add table pub_table;
select current_user;
drop publication p;
set role postgres;
drop table pub_table;
set role privileged_role;
\echo

-- comment on a privileged extension is elevated
create extension hstore;
comment on extension hstore is 'commented by privileged_role';
select obj_description(oid, 'pg_extension') from pg_extension where extname = 'hstore';
select current_user;
drop extension hstore;
\echo
