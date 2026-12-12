# ChangeLog

## Unreleased

## 0.4.rc3 — Release candidate (2026-12-11)

- Correct the release version metadata after the 0.4.rc2 release was published with an incorrect version. This candidate is intended to keep the project version, daemon runtime version, `homectl --version`, Varlink `GetInfo`, SlackBuild package default, and manual-page version aligned at `0.4.rc3`.
- No functional changes are intended relative to 0.4.rc2; this release candidate corrects the reported versioning issue.

## 0.4.rc2 — Release candidate (2026-12-09)

- Align the Meson project version, daemon runtime metadata, `homectl --version`, SlackBuild package default, and manual pages at `0.4.rc2`. Meson supplies the compiled version used by Varlink `GetInfo`, the startup log, and the client.
- Keep D-Bus `GetUserRecordByPID` account disposition consistent with UID/name lookups by sharing NSS classification for intrinsic, system, and regular accounts; add a regression assertion.
- Extend live Slackware validation of D-Bus manager lookups, name/UID Home object paths and properties, PID lookup, missing-home errors, and rejection of unsupported lifecycle operations.
- Validate Varlink user and group records by name and numeric ID, matching and conflicting selectors, missing records, service validation, malformed parameters, interface introspection, and unsupported enumeration.
- Verify Varlink membership success and negative cases, including supplementary-group membership, against native `getent` and `id` results.
- Record the live validation as an installed-runtime check; it supplements but does not replace the automated test suite, sanitizer runs, or final release review.
- Runtime validation: user reports ten consecutive days of reliable operation on the Slackware host `dad` as of 2026-12-06.

## 0.4.rc1 — 2026-11-26

- Classify NSS-backed user records by UID instead of marking every account regular: root/nobody are intrinsic, low-UID service accounts are system, and login accounts are regular; add regression tests.
- Add a read-only `homectl` client for listing and inspecting NSS accounts, with JSON output for both commands; it can be disabled at build time.
- Document Slackware runtime checks of D-Bus activation, Varlink socket recreation, user/group lookups, and membership streaming after daemon restart.
- Document the duplicate supplementary-group display seen in elogind 257.16 `userdbctl`: NSS and Varlink enumeration can both return the same memberships. Raw homed Varlink replies remain unique; no deduplication or elogind workaround is included.
- Align the README's `homectl` default with the Meson option and refresh the daemon manual page for the current release candidate.

## 0.4.rc — 2026-11-15

- Match the upstream read-only D-Bus reply `sbo` for name and UID lookups and expose the `UnixRecord` and `UserRecord` Home properties. An empty name resolves the D-Bus caller. The homed-specific PID lookup retains its `a{sv}b` reply.
- Share NSS user-record formatting across D-Bus and Varlink. Report `incomplete=false` on upstream-shaped replies because homed omits no privileged fields from its NSS records. Slackware tools continue to manage the accounts and their home directories.
- Add Varlink interface descriptions, require `service=io.systemd.Home`, and report unsupported lookup filters as `InvalidParameter`. Membership requests that select only a user or only a group require `more` and return all matching pairs.
- Separate the Varlink protocol, listener, workers, and connection accounting. Enforce 128 workers and up to 128 connections per UID, and reject frames larger than 1 MiB.
- Narrow the default D-Bus allowlist, validate the Varlink socket directory, and support Slackware's `/run/systemd` alias to `/run/elogind`.
- Drain Varlink workers and remove the socket on `SIGTERM` and `SIGINT`. Use the reconnect timer when the system bus disconnects.
- Add regression coverage for saturated shutdown, slot recovery, independent UID counters, socket safety, and read-only protocol replies. Installed Slackware checks verified unprivileged D-Bus activation, elogind lookup, and socket removal and recreation after `SIGTERM` before the release-candidate protocol changes.

## 0.4.beta — 2026-11-15

Beta prerelease following the 0.4.alpha development baseline. Slackware validation: 3/3 Meson suites and 33/33 individual tests passed. This is a prerelease; protocol hardening, security review, runtime integration, packaging review, and final release verification remain planned for 0.4.0.

- Fixed NSS supplementary-group lookup failures being mistaken for missing memberships across user-only, combined user/group, and group-only Varlink filters; report `ServiceNotAvailable` on failure.
- Added test-only supplementary-group failure injection, regression tests for all three filter modes, and a recovery check.
- Bounded `getgrouplist()` retries and group-count allocation, and removed duplicate supplementary group IDs from successful results.
- Snapshotted resolved passwd identity before subsequent NSS group lookups, with a combined-filter regression test.
- Added configurable `varlink-vendor` Meson option for Varlink service metadata.

## 0.4.alpha — Development baseline (date not verified)

Initial 0.4 development work, prior to the beta NSS error-handling fixes:

- Reported NSS home-directory availability through per-home `State`, `GetHomeByName`, `GetHomeByUID`, and `ListHomes`, without claiming managed-home activation; added consistency tests.
- Added isolated D-Bus integration tests for account and home lookups, enumeration, missing users, read-only properties, and unsupported lifecycle operations.
- Added isolated Varlink integration tests for user, group, and membership records, invalid requests, unsupported methods, service-name validation, persistent connections, and concurrent clients.
- Added mixed D-Bus/Varlink NSS concurrency coverage and private-path Varlink listener tests to avoid touching the production socket.
- Allowed unprivileged system-bus callers to use read-only `GetUserRecordByUID`, `GetUserRecordByName`, and `GetUserRecordByPID`.
- Kept Varlink connections open across multiple NUL-terminated requests, with pipelined-request tests.
- Unified Varlink supplementary-group membership results across user and group queries; added membership consistency tests.
- Added Varlink listener restart tests, bounded NSS mutex acquisition for D-Bus and Varlink requests, lock-contention tests, and simulated NSS provider re-entry coverage.

## 0.3.1

- Split startup and Varlink listener registration into separate syslog messages.

## 0.3.0

- Added a Varlink listener at `/run/systemd/userdb/io.systemd.Home` for the `io.systemd.UserDatabase` interface.
- Added NSS-backed `GetUserRecord`, `GetGroupRecord`, and `GetMemberships` lookups.
- Marked NSS-derived user and group records as incomplete because they do not contain managed-home metadata.
- Added Varlink request validation, NUL-terminated message handling, and errors for unsupported methods and lookup failures.
- Added JSON-GLib as a build dependency for Varlink message parsing and serialization.
- Updated the README and manual page with Varlink usage, build dependencies, and current compatibility limitations.
- Improved Varlink source formatting and corrected name/ID lookup validation and request framing.

## 0.2.0

- Corrected GetHomeByName and GetHomeByUID D-Bus output signatures and value order.
- Added GetUserRecordByPID alongside UID and name lookups.
- NSS-derived user records now report incomplete=true instead of claiming to be complete managed-home records.
- Added per-home D-Bus objects with read-only account properties and explicit unsupported lifecycle operations.
- Added per-home Changed and Removed signal declarations; lifecycle/storage mutations are not implemented.

## 0.1.0

- Initial non-systemd D-Bus compatibility baseline.
- Meson layout and Slackware packaging conventions modeled on nater1983/hostnamed main.
- Read-only NSS-backed home lookup methods.
