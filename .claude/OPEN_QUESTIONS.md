# Open questions

Provisional choices made in code or tests, waiting for a decision. Design questions are in `design.md`.

- **Is G0 a loose contact?** (GPIO 2, P2-11; 2.2b.) It was open in one run of `bringup/vga-picture` and joined in the next, with no repair reported. Provisional: taken as working. If green looks wrong later, run that test with the monitor's cable out.
- **A resistor for the clock cell?** (2.9, waiting for Andre.) Maxell allows at most 2 mA of charge for the ML2032 and the Nano has only a diode (`design.md` "Clock battery"). Claude's pick: 1k in the + wire. The battery line is on no header pin, only on the connector H3 (pin 1 +, pin 2 GND), probably SH1.0 2-pin, not confirmed.
