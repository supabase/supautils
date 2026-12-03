-- Extension names are used to build the path of the per-extension
-- custom scripts. For example an extension pg_net's before create
-- script will be looked up at the location
-- <extension_custom_scripts_path>/pg_net/before-create.sql
-- Interpolating the extension's names inside a file path presents
-- opportunities for an attacker to craft names which could lead
-- to path traversal attacks in an attempt to trick supautils into
-- running a script outside the configured extension_custom_scripts_path.
--
-- For example if an attacker runs create extension "../sibling" it
-- could make supautils look in a folder called sibling which is a sibling
-- of extension_custom_scripts_path. Similar paths can be constructed
-- to traverse arbitrary paths of the file system if we are not careful.
--
-- Although most of these extension names will be invalid due to Postgres
-- disallowing characters like / in extension names and will result in
-- the transaction failing, attackers can escape the transaction rollback
-- by capturing the side effects into a connection via extensions like
-- dblink in the script. Such side effects are not rolled back by the
-- transaction.
--
-- To make the attack practical an attacker has to first be able to write
-- their script at a certain location on the filesystem before running it,
-- so it's not practical today, but we are preventing such schenanigans as
-- a defence in depth measure.
\echo

create extension "../sibling";
\echo

create extension "..";
\echo

create extension ".";
