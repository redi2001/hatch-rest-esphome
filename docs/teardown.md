# Teardown

How to open the unit, with photos (in `teardown/`).

- Not needed to install the firmware: that goes [over Bluetooth](install.md). Open the unit only for a serial
  flash or a full backup.
- A single wire is soldered to the touch ring: don't rip it off when prying.
- The bottom rubber's sticky tape will likely be ruined, so you need a way to reattach it.

## Opening the device

### Tools required

| Tool | For |
|---|---|
| **Phillips screwdriver** | base, power board, top, center and diffuser screws |
| **Pry tool / spudger**, ideally metal (a small flat-head screwdriver also works) | touch ring and white inner ring |
| **Soldering iron and solder** | disconnecting and reconnecting the touch ring wire |
| **Tweezers or a hobby knife** | clearing the glue on the center-post connectors |
| **Double-sided tape** | re-sticking the touch ring and the bottom rubber |
| **3.3 V USB-to-serial adapter**, fine-tip iron, thin wire | the flash itself: soldering to the ESP32 module ([serial-flashing.md](serial-flashing.md)) |

### Steps

1. **Peel the grey rubber off the bottom.** It comes off easily.

   <img src="teardown/01-bottom.jpg" width="400" alt="Step 1: bottom label"> <img src="teardown/02-bottom.jpg" width="400" alt="Step 1: rubber removed, screws visible">
2. **Remove the 4 Phillips screws.** The plastic base comes off.

   <img src="teardown/03-bottom.jpg" width="400" alt="Step 2: base plate off">
3. **Remove the power daughter board** (silkscreen `RIoT_B…`, "RIoT Base"): 4 screws, then gently wiggle it free.

   <img src="teardown/04-bottom.jpg" width="400" alt="Step 3: power board in place"> <img src="teardown/05-power_board.jpg" width="400" alt="Step 3: power board removed">
4. **Remove the touch ring and speaker grille.** Turn the device right side up. Pry up at the outside edge of the
   touch ring; it's held by very sticky double-sided tape. Mind the wire attached to the touch ring.

   <img src="teardown/06-top_removed.jpg" width="400" alt="Step 4: touch ring and grille removed, wire still attached">
5. **Desolder the touch ring:** the single wire to it.
6. **Remove the 4 top screws** (step 4 photo). They're under the double-sided tape; keep as much tape as you can
   and expose only the screws. Then gently press the outside shell to deform it, pop it free from the base, pull it
   up and slide it off the touch ring wire.

   <img src="teardown/07-outside_removed.jpg" width="400" alt="Step 6: outer shell removed">
7. **Separate the top from the bottom.** Turn it over and remove the two large screws in the center. Two glued-on
   sets of wires go to the main board through the center post: a 2-pin power connector and a 3-pin JST
   (red/green/black). Carefully remove the glue, disconnect them and separate the halves.

   <img src="teardown/08-PXL_20261011_234229185.jpg" width="400" alt="Step 7: center post with the power and 3-pin connectors">
8. **Remove the diffuser:** 4 screws.

   <img src="teardown/07-PXL_20261011_234222518.jpg" width="400" alt="Step 8: diffuser and its 4 screws">
9. **Remove the white inner ring.** Pry between the outside edge and the white ring, working around the edge. That
   exposes the LED ring board (the removed ring is on the right).

   <img src="teardown/09-PXL_20261011_234410576.jpg" width="400" alt="Step 9: white inner ring removed, LED ring board exposed">
10. **Remove the main board.** While gently pushing up on the black connector on the bottom, push back the retention
    clips holding the board in.
11. **Done.** Solder to the module, back up and flash as in [serial-flashing.md](serial-flashing.md).

    <img src="teardown/10-main_board.jpg" width="400" alt="Step 11: RIoT Main board removed">

### Reassembly

Reverse the steps. Resolder the touch ring wire before refitting the shell, keeping it clear of the screws. Re-stick
the touch ring and the bottom rubber with fresh double-sided tape where the old tape is spent.

## What the photos confirm

| Item | Finding |
|---|---|
| Device | model **HBREST2** = Hatch **Rest (2nd gen)**; FCC ID `2AFYZ-HBREST2`, IC `23920-HBREST2`, input `5V⎓1A` (step 1 photos). Main board silkscreen **"RIoT Main V1.5", dated 2021-06-5**. So the firmware's "RIoT" is the Rest 2nd gen. |
| MCU module | **ESP32-WROVER-E** (printed on the can), **PCB antenna** variant (serpentine trace at the module end, no U.FL connector). Module FCC ID `2AFYZ-ESP32WROVERE`. Flash **16 MB** (`esptool flash-id`), so the full part is **ESP32-WROVER-E-N16R8** (16 MB flash, 8 MB PSRAM). See [Replacing the module](serial-flashing.md#replacing-the-module). |
| LEDs | separate LED ring board (marking `SKT1841LWAAW 622042B-U5`, step 9 photo) with **12 RGB LEDs (D1–D12) and 12 white LEDs (W1–W12)**: R/G/B drive the colour LEDs in common, the firmware's 4th LEDC channel drives the whites. |
| Serial/programming header | **none.** The plated through-holes next to the module on RIoT Main don't carry all of UART0 TX/RX, EN, IO0, GND and 3V3, and no other breakout does. Wires go straight to the module's pads ([serial-flashing.md](serial-flashing.md)). |
| Not visible in photos, found on the bus | accelerometer: MiraMEMS **DA213** at I2C 0x27 (read by its ID). This (non-Plus) unit has **no GreenPAK** (0x10 absent from the bus scan). See [hardware-map.md](hardware-map.md), [open-questions.md](open-questions.md). |
