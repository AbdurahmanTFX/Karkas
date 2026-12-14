# Karkas Hub protocol (client side)

What the open Karkas client sends to a Karkas Hub and what it expects back (docs/adr/0062). The Hub itself is
a separate service. Protocol version 1.

## General

- HTTPS, JSON bodies, paths under `/v1/`.
- Every request carries `x-karkas-protocol: 1` and `x-karkas-client: karkas <version>`; authenticated ones
  `authorization: Bearer <access token>`.
- Errors: `{"error": "<code>", "message": "<text>"}`; `429` may carry `retry-after` (seconds).
- The client retries `429` and `5xx` with back-off, honouring `retry-after` (at most 5 tries).
- The token lives in `~/.config/karkas/credentials.json` (owner-only permissions) or in `KARKAS_TOKEN`; never in
  a project file or a log.

## Login (OAuth device authorization, RFC 8628)

```
POST /v1/auth/device   {"client": "karkas", "device_name": "<host>"}
  200 {"device_code", "user_code", "verify_url", "interval_s", "expires_s"}
POST /v1/auth/token    {"device_code": "..."}
  400 {"error": "authorization_pending" | "slow_down"}     keep polling every interval_s
  200 {"access_token", "refresh_token", "expires_s", "user"}
  other                                                     refused or expired
POST /v1/auth/refresh  {"refresh_token": "..."}
  200 {"access_token", "refresh_token", "expires_s", "user"}   the old pair stops working
  401 {"error": "invalid_grant"}                                 log in again
POST /v1/auth/logout   (authenticated)                     200 / 204
GET  /v1/me            (authenticated)
  200 {"user", "plan", "status", "usage_today"}
```

## A turn of a schema role

The agent loop and its tools run in the client; the Hub answers one turn like a model API.

```
POST /v1/ai/turn   (authenticated)
{
  "role": "orchestrator" | "navigator" | "architect" | "adapt" | ...,
  "block": "<block or root>", "ticket": "T-NNNN", "run": "<journal file>",
  "prompt": {"id": "<role>", "version": "<client version>"},
  "model": "<the tier's model, e.g. schema>",
  "system": "<system text>",
  "tools": [{"name", "description", "input_schema"}],
  "messages": [{"role": "user" | "assistant", "content": [blocks]}],
  "max_tokens": 4096, "effort": "low"
}
200 {
  "content": [{"type": "text", "text"} | {"type": "tool_use", "id", "name", "input"}],
  "stop_reason": "tool_use" | "end_turn" | ...,
  "usage": {"input", "output", "cache_read", "cache_write"}
}
```

Content blocks of messages: `{"type": "text", "text"}`, `{"type": "tool_use", "id", "name", "input"}`,
`{"type": "tool_result", "tool_use_id", "content", "is_error"}`. Any other block in an answer (`thinking`,
`redacted_thinking`, ...) is opaque: the client keeps it and sends it back unchanged in the same place of the
assistant turn (models need their thinking blocks replayed exactly).

The answer also carries `"fair_use": {"state": "ok" | "queued", "queue_ms"}`.

**Long turns.** A turn can take minutes. After a while the Hub sends `200` and a space every few seconds so
proxies keep the connection, then the JSON (parsers skip leading spaces). An error after that point comes in
the body as `{"error", "message", "status", "retry_after"?}`: the client treats it as that status (retries
`429` and `5xx`).

**Refresh.** On `401` the client refreshes its saved login once (`/v1/auth/refresh`) and repeats the turn.

| Status | The client says |
|---|---|
| 401 | not logged in or the session ended: `karkas login` |
| 402 | no active subscription: `karkas account` |
| 403 | the Hub refused the request (role or tools not allowed), with its message |
| 409 | this Karkas is too old for the Hub: update it |
| 413 | the request is too large for the role |
| 422 | the model could not answer this turn (not retried) |
| 503 | the model is busy or the Hub has none yet (retried) |
| 429 | fair use: waits `retry-after`, then tries again |
