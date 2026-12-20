# API keys

The [Character Ripper](character-ripper.md) needs a GW2 API key to see your
characters.

## Make a key

1. Go to <https://account.arena.net/applications> and sign in.
2. Click **New Key**. Give it any name.
3. Tick **account**, **characters** and **builds**. Create it and copy it.

## Add it to Castlemist

1. Open **Tools > Character Ripper (GW2 API)...**.
2. Click **Manage keys...**.
3. Paste the key, give it a name, and click **Save / Add**.

**Rename** and **Remove** change saved keys.

## Where keys are kept

| | |
| --- | --- |
| File | `%APPDATA%\castlemist\api_keys.dpapi` |
| Safety | encrypted for your Windows account. Another user or PC can't read it. |
| Sent to | only `api.guildwars2.com` |

Copying the file to another PC doesn't move the keys. Add them again there.
Only add keys on a PC you trust.

## Older versions

Older Castlemist kept keys in a plain `api_keys.json` beside the exe. The
first time, Castlemist moves them into the encrypted file. It then asks if
you want to delete the plain file. **No** is the default.

## Good to know

- **Damaged key file:** Castlemist says so and leaves it alone. Delete it
  and add your keys again.
- **Plain keys (not encrypted):** set `CASTLEMIST_PLAIN_KEYS=1`, or pass
  `--plain-keys` on the command line. Then only `api_keys.json` is used.
- **Several Castlemist windows:** they take turns. If another window changed
  the keys, **Manage keys** reloads and asks you to try again.

**See also:** [Command line: keys](../../cli/characters.md#api-keys).
