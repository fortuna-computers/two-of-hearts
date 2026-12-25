# Open questions

Provisional choices made in code or tests, waiting for a decision. Design questions are in `design.md`.

- **Is G0 a loose contact?** (GPIO 2, P2-11; 2.2b.) It was open in one run of `bringup/vga-picture` and joined in the next, with no repair reported. Provisional: taken as working. If green looks wrong later, run that test with the monitor's cable out.
- **How does the computer keep the time without power?** (2.9b, Andre decides.) Not with a cell on the Nano's battery connector: the reset line, which falls with the power, restarts the P4's clock (2.9a, measured 2026-12-24; `design.md` "Clock battery"). Claude's pick: a DS3231 module, with its own cell, on the Qwiic connector. Until then no cell is bought.
- **Why did the card stop answering once?** (2.3b.) In the first run of `bringup/sd-video`, with the code still in flash, a read failed with a timeout (0x107) after about 3 minutes, and every command after it, until the power cycle. Not seen again, in two full runs and the short ones. Provisional: taken as a one-off; the OS can switch a stuck card off and on.
- **Setting the full-speed bit ourselves.** (2.5b, not tried yet.) IDF 6.1.1 refuses the USB host's `fsls_only`. Provisional: our code sets the controller's bit (`HCFG.fslssupp`) before the port is powered, and again if it is lost. Remove it, and use the option, when we move to an IDF release that has it (it is in the `release/v6.1` branch).
- **Which clock and rate does sound use?** Pick (2.6a, 2026-12-24): the 160 MHz clock at 48,000 samples/s, the standard rate. On widescreen the video holds the APLL; at 48,000 this clock is uneven, but Andre heard no difference between it, the even 48,077 and the APLL. Not yet tried together with the video (2.6b).
