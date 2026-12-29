# `/net/wifi/known`, saved, with fixed addresses (7.15g2)

Goal: known networks survive a restart, and each may have a fixed address. After 7.15g1 and 7.10b.

Decisions: `modules/kernel/net.md` "A Wi-Fi network is saved only after joining it works", "Without a card, a joined Wi-Fi network isn't saved", "A fixed address belongs to each Wi-Fi network"; DECISIONS "`/settings/secrets` is encrypted on the card".

## Saved

- In `/settings/secrets`: `wifi/NAME/password`, `address`, `prefix`, `gateway`, `name_server`; those without a value are missing. `/` and `~` of a name written as keys want them (`db-key.h`).
- `kernel/settings.h` is only for `/settings/system`, so the thread `wifi` uses `db_open`, `db_set_...`, `db_flush` and `db_close` itself, for each save. Only its own keys change, so other secrets stay.
- **Read once**, in the thread, after `ready`. A wrong entry: a line in the log without its value, and it is ignored. A change made directly there counts at the next start, as for the other settings.
- **Written** when a first join worked (address or not yet), when a password was replaced and worked, when an address changed, and at a removal. At once, not after 2 s: each is one action of the user.
- An error (`ERROR_SETTINGS_NO_CARD`, a full card): the network works, `saved` is false, a line in the log. It isn't tried again until the next change of that entry. A removal that can't be saved: the update has already returned, so a line in the log says that it will be back at the next start.
- The password is wiped from every copy that this code makes.

## Fixed addresses

- `known/NAME/address`, `prefix`, `gateway`, `name_server`: the rules of `/net/interfaces/ethernet` (7.15f), with one difference: there is no `automatic`; removing `address` makes it automatic, and takes the other three away.
- May come with a new network, in its first flush, or later. In the present network it takes effect at once, with `network_set_interface`; open connections break then.
- Given to the driver before each `wifi_join`, or automatic if there is none.

## Tests

`test/kernel/net-wifi-known.c`, `fresh`, both, with fake drivers and a card and NVRAM as in 7.10b's tests: saved only after it worked; read at the start, and joined; a failed one never saved; replaced password, bad: the old one is still saved; removed; no card, then a card and a new change; a full card; a name with `/`, `~`, a quote and an emoji; a wrong entry in the file; other secrets untouched; the password isn't in the card's bytes; each refusal of an address; a fixed one on one network and automatic on the other, changing between them.

`test/pc/restart.c`: joined, restarted, joined again.

`make test-all`.

## Documents

`doc/internals/net.md`. `doc/user/settings.md`: where Wi-Fi passwords are, a fixed address. Code map.
