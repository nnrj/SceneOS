# SceneOS automation protocol

[Running aid](../development/automation.md) · [JSON Schema](../../scene.ai-1.schema.json) · [Service requests](process.md)

## Transport and validation

The kernel registers the boot instance of `/bin/aid` as service 2. Use
`ai_request(message, size, reply, deadline)` from `<automation.h>` and
`user/libc/automation.c`. Allocate 2049 bytes for the NUL-terminated reply.
The return value counts wire bytes or gives a negative transport error.
The sender PID, token and absolute monotonic nanosecond deadline come from
call 46. No JSON field can set these or confer authority.

`scene.ai/1` is an experimental pre-1.0 contract. One request and one reply,
each 1–2048 bytes of UTF-8 without BOM or trailing NUL. The
[RFC 8259](https://www.rfc-editor.org/rfc/rfc8259.html) subset accepts objects
up to three levels deep, 31 members total, strings without U+0000, booleans
and unsigned decimal integers through 2^64−1. No arrays, null, signed or
fractional numbers. Reject unpaired surrogates, malformed UTF-8, duplicate
decoded names, unknown fields and trailing non-whitespace. Apply wire checks
before the [2020-12 schema](https://json-schema.org/draft/2020-12/json-schema-validation).
Use the root for requests, `#/$defs/reply` for replies and the requested
`<action>.result` definition for a success payload.

```json
{
  "protocol": "scene.ai/1",
  "request_id": "example-1",
  "action": "fs.copy",
  "arguments": {"source": "/data/a.txt", "destination": "/data/b.txt"},
  "options": {"overwrite": false, "dry_run": true}
}
```

```json
{"protocol":"scene.ai/1","request_id":"example-1","ok":true,"result":{"created":false,"confirmation_required":true,"bytes":6}}
```

`request_id` contains 1–40 ASCII letters, digits, underscores or hyphens.
An error returns `ok:false` and an `error` string instead of `result`. The ID is
empty if the document or ID could not be decoded. The schema enumerates errors.

## Actions and permission scope

All clients may request the following bounded reads and previews. Each creation
or launch needs separate approval. These are gateway permissions. The current
native application environment still allows direct VFS calls.

| Action | Capability | Required arguments | Result and restrictions |
| --- | --- | --- | --- |
| system.info | system.read | {} | uptime_ns, schedulable cpu_mask |
| system.propose | intent.classify | text | Proposal only. Returns action, app, operands, score and margin |
| system.calculate | math.evaluate | expression | Decimal string value from calc, invalid_expression on error |
| process.info | process.self | {} | Caller pid and current parent from the live request |
| network.info | network.status | {} | Link and IPv4 configured booleans from netd, unavailable without service |
| window.list | window.read | {} | Counts of visible and minimized ready clients, unavailable in console mode |
| fs.stat | fs.metadata | path | File or directory type and bytes |
| fs.copy | fs.create | source, destination | created, confirmation_required, bytes. New file only |
| window.open | window.launch | app | started, confirmation_required and PID on launch. Calculator, Counter or Files |
| system.audit | audit.self | id | Latest retained event for this caller and ID, not_found if absent |

Only fs.copy and window.open accept `options`. Optional `dry_run` defaults
to false. True checks policy and arguments without committing, reserving
space or starting a dialog. Only fs.copy accepts `overwrite`, always false.
Reads cover children of /share and /data. Writes cover children of /data.
Paths are absolute and fit in 64 bytes including separators. Components use
ASCII alphanumerics, underscore, hyphen and interior dots. Hidden names,
empty components, dot traversal, tilde aliases and the root data files
SCENE.CFG and SCENE.TMP are denied. Invalid scope returns `scope_denied`.
FAT comparison rules still apply. No arbitrary executable, shell string,
deletion, keystroke or approval field is accepted.

Proposal text takes 1–256 UTF-8 bytes. The model returns a numeric class and
integer scores. The gateway maps ten classes to system, process, network or
window summaries, calculation, metadata, copy and three app launches. Only
window.open has a nonempty app. The operand count is zero, one expression
or path, or two paths. Score and lead over the runner-up use thousandths
with minima of 470 and 110. Abstention returns `unknown_intent`, an absent
model `unavailable`. Inference calls are capped at one second. A proposal
carries no parameters, consent or rights. Audit omits the phrase. Submit an
independent, fully checked action request for execution.

## Confirmation, replay and audit

The display owner shows the kernel PID, request ID, exact paths and byte
count or the application. Only fresh input after presentation and queue
drain can approve. The desktop and gateway correlate a one-use ticket.
One review can be pending for at most 30 seconds or the caller's earlier
deadline. Other clients can read during review. Missing desktop, denial,
another review and expiry return `confirmation_unavailable`, `denied`,
`busy` and `timeout` respectively. Transport expiry can precede a reply.
After approval the gateway checks the waiting PID again. File copy uses the
original filesystem revision, a stable source, private tracked staging and
exclusive publication. A concurrent modification may return `changed`.
Cancellation is checked between chunks. Expiry cannot undo a completed
publish or spawn. `outcome_unknown` means the launch reply was lost.
Inspect history before submitting a different ID.

Retry with the same PID, ID and identical wire bytes for a cached reply.
Changed bytes on a retained valid request give `id_conflict`. In-flight
cleanup gives `busy`. The 48-slot table can evict old reads, previews and
failures. Successful mutations and uncertain launches remain pinned until
caller exit, at most 16 per live caller. Saturation gives `receipts_full`
before execution. Use a fresh ID to commit after a preview. The service
does not promise replay protection across boots or different processes.

The 128-entry private RAM ring records sequence, completion time_ns, PID,
validated ID, action, capability, bounded path or app, destination, preview,
decision, outcome and delivery. It omits file contents, expressions and raw
requests. Self queries cannot read another process. The registered desktop
can browse retained entries with F10 after callers exit. Invalid or oversized
fields may be blank. History is local and volatile. No persistent audit
store or multi-user boundary is implied.

