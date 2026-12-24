# Open questions

Provisional choices made in code or tests, waiting for a decision. Design questions are in `design.md`.

- **Is G0 a loose contact?** (GPIO 2, P2-11; 2.2b.) It was open in one run of `bringup/vga-picture` and joined in the next, with no repair reported. Provisional: taken as working. If green looks wrong later, run that test with the monitor's cable out.
- **A resistor for the clock cell?** (2.9, waiting for Andre.) Maxell allows at most 2 mA of charge for the ML2032 and the Nano has only a diode (`design.md` "Clock battery"). Claude's pick: 1k in the + wire. The battery line is on no header pin, only on the connector H3 (pin 1 +, pin 2 GND), probably SH1.0 2-pin, not confirmed.
- **Why did the card stop answering once?** (2.3b.) In the first run of `bringup/sd-video`, with the code still in flash, a read failed with a timeout (0x107) after about 3 minutes, and every command after it, until the power cycle. Not seen again, in two full runs and the short ones. Provisional: taken as a one-off; the OS can switch a stuck card off and on.
- **Setting the full-speed bit ourselves.** (2.5b, not tried yet.) IDF 6.1.1 refuses the USB host's `fsls_only`. Provisional: our code sets the controller's bit (`HCFG.fslssupp`) before the port is powered, and again if it is lost. Remove it, and use the option, when we move to an IDF release that has it (it is in the `release/v6.1` branch).
- **Which clock and rate does sound use?** (2.6a, not tried yet.) On widescreen the video holds the APLL, so sound takes the 160 MHz clock: at 48,000 samples/s it is uneven, at 48,077 even. Provisional: 48,000 if Andre hears no difference; else 48,077, treated as 48,000 by the OS, which plays 0.16% fast (about 0.1 s per minute).
