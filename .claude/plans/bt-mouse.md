# Nano: the driver `bt_mouse` (5.8f)

Goal: a paired Bluetooth mouse is an ordinary mouse of the kernel. After 5.8e, when Andre has a Bluetooth **LE** mouse. The test firmware 2.4e need not come first: this tries the same things.

Decisions: `modules/kernel/drivers.md` "Bluetooth keyboard and mouse (5.8)".

- `platform/nano/bt-mouse.c`: `MouseDriver`, kernel name `bt_mouse`, `uses = &bt_driver`. The shape of `bt-keyboard.c`, without lights. `bt-hid.c` already tells which peers are mice.
- Reports: Bluetooth gives them without their number, and `hid_mouse_report` wants it first when the layout has one. The driver puts it in front, in a buffer of its own, only if `report_id` isn't 0.
- Put the mouse's description and one report of each kind into `test/pc/hid.c`.
- Test `test/nano/bt-mouse.c`, `fresh`, passes without a mouse: restarts. `bt-mouse:watch`, by hand with Andre: pairs with `number_required` false, prints movement, buttons and wheel for 30 s; off and on; a restart of each driver; the RK302 connected at the same time.
- Note how often reports come, and whether the movement feels smooth with the Wi-Fi in use, if 5.10 exists.
- Documents: `nano.md` "Bluetooth"; the Code map; OPEN_QUESTIONS "A Bluetooth mouse's report number" goes; the row 2.4e goes to TASKS_DONE with this one if nothing of it is left.
