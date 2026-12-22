# Open questions

Provisional choices made in code or tests, waiting for a decision. Design questions are in `design.md`.

- **Dumb terminal pins.** Provisional: RX on GPIO 46, TX on GPIO 36, the only two free after VGA. TX idles high, which agrees with GPIO 36's strapping pull-up. It uses the last free pins.
