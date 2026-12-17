# Sign-in with a server owner's portal (`discord:` identifiers)

A server can ask its players to prove who they are. The owner runs a small web service (the *portal*) that signs
players in with Discord; VI:MP never sees a Discord password or secret, and the server believes nothing a game says
about itself. Off by default.

## Server

```
set vimp_identity required                      # off (default), optional or required
sets vimp_identity_url "https://portal.example"  # the portal the launcher signs in with
set vimp_identity_verify_url "http://10.0.0.5:3001/vimp/v1/ticket"
set vimp_identity_key "a long random key"        # never `sets` or `setr`
```

With `optional` or `required`, `info.json` also says `vimp_identity_url` and `vimp_identity`. A confirmed player has
`discord:<id>` in `GetPlayerIdentifiers` (already inside `playerConnecting`), in ACE (`identifier.discord:<id>`) and
for bans. With `required`, a game without a confirmation is refused.

A confirmation lasts 12 hours in the server's memory for that `license:`, so a reconnect, or a portal that is away,
does not put confirmed players out. A refusal by the portal (a banned account) ends it at once.

## The portal

1. `GET <url>/launcher/connect?port=<p>&state=<s>&challenge=<c>`: signs the player in, asks them to confirm, and
   redirects to `http://127.0.0.1:<p>/?code=<code>&state=<s>` (RFC 8252, PKCE `S256`).
2. `POST <url>/launcher/api/token` `{"code","verifier"}` → `{"token","name"}`.
3. `POST <url>/launcher/api/ticket` `{"server":"host:port"}`, `Authorization: Bearer <token>` → `{"ticket"}`: 16 to 64
   letters and digits, single use, short-lived. **Issue tickets only for your own servers' addresses**, so that
   another server naming your portal gets none. HTTP 401 makes the launcher forget the token.
4. `POST <url>/launcher/api/logout`, `Authorization: Bearer <token>`.
5. The server redeems: `POST <vimp_identity_verify_url>` `{"ticket"}`, `Authorization: Bearer <vimp_identity_key>` →
   `200 {"ok":true,"discord_id":"..."}` or `200 {"ok":false,"reason":"..."}`. Anything else counts as "away".

Errors of the launcher calls are `{"error":"text for the player"}`.

## The player

The server's details in the launcher show "Sign in with Discord"; or `vimp sign-in <host:port>`. The token is kept in
`signins.txt` beside `config.ini`, encrypted for the Windows user (DPAPI). Joining by hand, without the launcher,
sends no ticket.

## Limits

The game protocol is not encrypted: someone who can read a player's traffic can take a ticket and keys and use them
first. The same already holds for the install key.
