# Protocol

How the counter talks to a TCGLense server. [Back to the README](../README.md).

The device speaks the **Life-counter devices API contract** in TCGLense's
[docs/api-contracts.md](https://github.com/PNRxA/tcglense/blob/main/docs/api-contracts.md#life-counter-devices-api-contract)
(`/api/life-devices/device/…`), including its "What the firmware must do"
rules. The server feature lands with the TCGLense pull request for issue #852
and is off unless the server runs with `LIFE_DEVICES_ENABLED=true`.

| Call | Purpose |
|---|---|
| `POST /pair` | `device_secret`, `user_code`, `verification_url` (shown as a QR), `expires_in`, `interval` |
| `POST /token` | poll every `interval` s: `pending` → `approved` + `tcgd_…` token (exactly once) |
| `GET /games?limit=12` | the account's active games (the list) |
| `POST /games` | start: `{player_count, starting_life, format?}` or a rematch `{from_game_id}` |
| `GET /games/{id}?since=<version>&wait=25` | read / long-poll one game |
| `POST /games/{id}/players/{player_id}/life` | `{delta, change_id}` |

## Where the contract left a choice

The firmware takes the conservative reading wherever the contract is silent:

- **12 hours "from the first send"** is counted from the first send
  *attempt*. A change frozen without Wi-Fi and never sent has no expiry: the
  server has never seen its `change_id`, so it can't apply twice.
- A write answered **`400`/`415`** (named only among the body checks) is
  dropped like a `422` — resending the identical body can't succeed — and the
  game re-read. Any status the contract doesn't name (`403`, `3xx`, …) is
  treated like a `5xx`: kept, retried with backoff, subject to the 12 h limit.
- A **`200` whose body doesn't parse** clears the slot (it applied) and
  re-reads the game.
- Besides the ~700 ms quiet period, a run is also frozen after **2.5 s of
  continuous turning**, so a long spin shows up in the app while it happens.
- **A change that was sent but not answered** may or may not be in the totals
  the server reports meanwhile (the long poll often answers before the write
  does). So its seat stays at the last total known to be without it, plus the
  change; the other seats, the version and a finished game are taken at once.
  The change's own answer (or a re-read, if it is refused or expires) settles
  the seat. Until then an app-side change to that same seat isn't shown.
- **A write's answer overtaken by a newer read** (a poll or re-read adopted
  since the write was sent) only settles the change. The game it carries may be
  older, and versions have no order, so unless the version is the same the game
  is kept and read again. A finished game stays finished.
- **Starting a game** is retried only after a `429` (refused before it ran);
  a timeout or `5xx` is never resent — the device goes back to the list. A
  rematch answered `404` goes back to the list too.
