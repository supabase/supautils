-- non-superuser privileged role
set role privileged_role;
\echo

-- non-superuser non-privileged role cannot manage bypassrls role attribute
set role rolecreator;

-- the error message changed in PG14
do $$
begin
  create role r bypassrls;
  exception when insufficient_privilege then null;
end;
$$ language plpgsql;

create role r;
alter role r nobypassrls;
alter role r bypassrls;
drop role r;

set role privileged_role;
\echo

-- member of privileged_role can do privileged role stuff
set role privileged_role_member;

grant testme to authenticator;

-- duplicate create role reports "already exists"
create role testme bypassrls;

set role privileged_role;
\echo

-- privileged_role can do GRANT <role> to <reserved_role>
grant testme to authenticator;
\echo

-- The role specified in `in role` can be either an actual role
-- or `current_user`, `current_role` and `session_user` which
-- resolve to an actual role/user. Test that these are resolved
-- before elevating to superuser to avoid privilege escalation
-- attacks.

-- Not that it matters much but set session authorization to
-- privileged_role to test that session_user resolves to it.
set session authorization privileged_role;

create role in_role_current_user in role current_user;
create role in_role_current_role in role current_role;
create role in_role_session_user in role session_user;

-- Now confirm that they are not members of postgres, which
-- is a superuser in the test setup.
select
  prm.rolname as created_role,
  prr.rolname as member_of
from pg_roles prm
join pg_auth_members pam
on prm.oid = pam.member
join pg_roles prr
on pam.roleid = prr.oid
where prm.rolname in (
  'in_role_current_user',
  'in_role_current_role',
  'in_role_session_user'
)
order by prm.oid;
\echo

-- Test that specifying a superuser directly is also not allowed
create role in_role_postgres in role postgres;
\echo

-- Although not a privilege escalation risk, also test the `role`
-- and `admin` options which accept a role to ensure they are 
-- also resolved before elevation for consistency.
create role role_current_user role current_user;
create role role_current_role role current_role;
create role role_session_user role session_user;
create role admin_current_user admin current_user;
create role admin_current_role admin current_role;
create role admin_session_user admin session_user;

select
  prr.rolname as created_role,
  prm.rolname as has_member,
  pam.admin_option
from pg_roles prr
join pg_auth_members pam
on prr.oid = pam.roleid
join pg_roles prm
on pam.member = prm.oid
where prr.rolname in (
  'role_current_user',
  'role_current_role',
  'role_session_user',
  'admin_current_user',
  'admin_current_role',
  'admin_session_user'
)
order by prr.oid;
\echo

-- Nobody ended up a member of a superuser
select count(*) as superuser_members
from pg_auth_members m
join pg_roles g on g.oid = m.roleid
where g.rolsuper;

reset session authorization;
reset role;
drop role if exists
  in_role_current_user,
  in_role_current_role,
  in_role_session_user,
  role_current_user,
  role_current_role,
  role_session_user,
  admin_current_user,
  admin_current_role,
  admin_session_user;
set role privileged_role;
