# Case for the ESP32-S31-Function-CoreBoard-1, an InnoMaker AMP Pro Mini amplifier and a Waveshare 8Ω 5W speaker

A 3D-printed case for Tape Deck on the board that has no screen.

**Not printed yet.** Print `fit-test.3mf` first (about 72 g) and go through [what it should show](#what-the-fit-test-should-show).

## What it holds

It is made for exactly these parts. Others won't fit without changing the sizes in `source/`.

| Part | Which one | Where it goes |
|---|---|---|
| Board | [Espressif **ESP32-S31-Function-CoreBoard-1**](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s31/esp32-s31-function-coreboard-1/user_guide.html), 65 x 55 mm | In the back of the case |
| Speaker, one | [Waveshare **8Ω 5W Speaker**](https://www.waveshare.com/8ohm-5w-speaker.htm), SKU 14595, 100 x 45 x 21 mm, two cones in one plastic box | In the front, under the cassette, plugged into the board |
| USB memory stick | Drawn with a Samsung BAR Plus, 15.5 x 12 mm. Smaller ones fit too, if enough stands out to grip | In the board's USB-A socket, through the left side |
| Amplifier | InnoMaker **AMP Pro Mini** hat (Infineon MA12070P, "2x80W"), 65 x 30 x 28.5 mm | Beside the speaker, green terminals toward the right side. Joined to the board by jumper wires only, [see below](#wiring) |
| Power in | **Lonely Binary USB-C PD Trigger** 100W, 5-20V, with its screw terminal, 27 x 11 mm | In the back right corner, its socket at the opening marked POWER |
| 5 V converter | **DROK DC 6-30V to 5V**, 3 A, the bare board of 17.5 x 12 x 4.3 mm | Beside it, turns the charger's voltage into the CoreBoard's 5 V |

**It does not fit** the boards with a screen, such as the ESP32-S31-Korvo-1 or Waveshare's touch boards.

| | |
|:---:|:---:|
| ![The closed case: a cassette on top whose reels are the speaker grille, and the amplifier's vents beside it](pictures/closed.png)<br>Closed | ![The same without its top: the boards, the speaker, the two small power boards and the memory stick, each named](pictures/inside.png)<br>Without its top: what goes where |

## The design

- 152 x 131 x 41 mm, for one color: a life-size cassette whose two reels are the grille over the speaker's two cones, a sloped row of piano-key shapes in front (relief only), ribbed vents.
- **PLAY** is a real key. It presses BOOT: short is play or pause, long is stop, 3 s forgets the Wi-Fi networks. **Reset** is a pinhole behind it, since a restart can hang the stick.
- Lamp opening over the RGB LED, five small holes over the microphone.
- Left side: one opening for the memory stick, with the Ethernet socket beside it. The sockets end flush with the board, so they lie about 3 mm behind the outside of the wall. The opening is wide enough for the stick's body and for fingertips. Back: two USB-C openings of 14 x 9 mm, lettered POWER (the charger, for everything) and DEBUG (a computer). The UART USB-C port stays covered.
- The speaker sits on loose pegs and is pressed against the grille by foam.
- **Antenna:** it points to the right, into an empty part of the case. The board has plain pins instead of screws on that side, the amplifier lies in the front corner, 43 mm from the board by the model, and the power boards 50 mm or more.
- **Amplifier:** screwed to four posts under the top. On the right side are two windows for wires to the green terminals, so bigger speakers can be connected from outside. Its supply comes from inside, and its round jack stays covered. A wide slot above lets a screwdriver reach the terminals' screws. It has vents above and below.
- **Power boards:** neither has screw holes, so each lies in a seat under the top, and posts on the bottom plate hold it there. A stop behind the USB-C board takes the push of the plug.
- The height comes from the amplifier: its socket reaches 14 mm below the board, and jumper plugs stand on the pins above it.

## Files

| File | What |
|---|---|
| `fit-test.3mf` | Port corner of the shell, board supports, PLAY key, speaker gauge, amplifier corner, seats of the power boards |
| `tapedeck-enclosure-plate-1.3mf`, `-plate-2.3mf` | The full print, on two plates of 220 x 220 mm, about 180 g |
| `stl/` | Each part by itself, lying as it is to be printed |
| `pictures/` | The pictures on this page |
| `source/` | Parametric source (Partdown, sizes as named `param` lines) and STEP files |

## Print settings (PETG)

- 0.4 mm nozzle, 0.2 mm layers (PLAY key 0.16 mm), 4 walls, 20 to 30 % infill.
- **No supports.** Shell with its face on the bed, bottom plate with its outside on the bed, PLAY key with its cap on the bed. A textured plate gives the face its finish.
- Use your filament's usual PETG temperatures. Print the outer walls slowly.
- If holes come out tight, use the slicer's elephant-foot compensation, about 0.15 mm.

## Hardware

- 3 screws M3 x 10 countersunk (front corners, back right corner)
- 4 screws M2.5 x 8 pan head, for the amplifier
- 2 screws M2.5 x 20 countersunk. They go through the bottom plate and the board, on the side of the sockets, into the shell
- Soft self-adhesive foam, 2 to 3 mm thick, two strips of up to 26 mm and a bit of 6 x 6 mm
- 9 jumper wires, socket to socket, 15 cm
- A USB-C PD charger of 45 W or more that offers the voltage you set, and a cable. 15 V and 20 V are common, 12 V is not. Above 3 A the cable must be a 5 A one.
- A Schottky diode, 3 A and 40 V, such as 1N5822 or SS34
- Red and black stranded wire: 0.75 mm² (18 AWG) to the amplifier, 0.5 mm² (20 AWG) for the 5 V. Two jumper sockets for the CoreBoard's pins, heat-shrink tubing
- Soldering iron and multimeter
- 4 stick-on rubber feet, 10 mm. They also let air in from below.

## Wiring

**Never push the amplifier onto the CoreBoard.** Both have 40 pins, but in another order. Not tried with a real amplifier yet.

| CoreBoard, J2 | Amplifier, pin of the Raspberry Pi's 40 | What |
|---|---|---|
| 1 | 6 | Ground. First on, last off |
| 8 | 39 | Ground |
| 13 | 12 | I2S bit clock |
| 14 | 35 | I2S left/right clock |
| 15 | 40 | I2S data |
| 16 | 8 | /ENABLE |
| 17 | 10 | /MUTE |
| 18 | 3 | I2C data |
| 19 | 5 | I2C clock |

- Leave the amplifier's 5 V pins (2 and 4) free. They are an output.
- SDA and SCL may need 4.7 kΩ each to 3.3 V (J2 pin 35 or 36).
- **Green terminals**, from the jack's side: + supply, ground, Right +, Right -, Left +, Left -. Go by the print on the board. Never use the round jack as well.
- **The built-in speaker stays on the CoreBoard's own speaker plug**, so the deck plays without external speakers. Never connect it to the amplifier as well.
- **External speakers** (4 to 8 Ω) go on the green terminals, with the charger unplugged. The firmware for the amplifier is still being worked on and not in this repository yet. It has a choice of Bluetooth, internal and external speakers, and starts with internal. Not tried yet.

### Power

One USB-C charger feeds everything:

```
charger > USB-C power board, 12, 15 or 20 V +-> amplifier, + and ground terminals
                                            +-> diode > DROK, 5 V > CoreBoard, J2
```

| From | To |
|---|---|
| USB-C board, VCC | Amplifier, + supply terminal |
| USB-C board, GND | Amplifier, ground terminal |
| USB-C board, VCC | Diode, then the DROK's + input. The diode's stripe points to the DROK |
| USB-C board, GND | The DROK's input ground |
| The DROK's 5 V output | CoreBoard, J2 pin 39 |
| The DROK's output ground | CoreBoard, J2 pin 37 |

- **Measure before you connect anything.** Set the three switches by the table on the back of the USB-C board (12 V 0 0 1, 15 V 0 1 1, 20 V 0 1 0), plug in the charger, and measure VCC against GND. If the charger doesn't offer that voltage, you get another one. Then the DROK alone: 4.9 to 5.2 V. More than 5.5 V would harm the CoreBoard.
- **15 V is a good start:** nearly every charger of 45 W has it. 20 V is louder. All three are within the amplifier's 9 to 24 V and the DROK's 6 to 30 V.
- **Why the diode:** with the charger unplugged and a computer on DEBUG, the computer's 5 V could run backward through the DROK into the amplifier.
- **DEBUG while the charger is in:** Espressif's schematic has a chip (U2, LM66200) between the two USB-C ports and the 5 V pins that keeps current from running back into the computer. So both may be plugged in, by the schematic. Not tried yet.
- InnoMaker warns that plugging in under power can destroy the amplifier's chip. So do all wiring with the charger unplugged, and put the cable in the deck before you put the charger in the wall.
- Put heat-shrink on every soldered joint. Bare ends that touch would short the charger.

## Assembly

1. Solder and measure the supply first, [see Power](#power). Then unplug it.
2. Lay the shell on its face. Drop the PLAY key into its guide, cap first. It should slide freely.
3. On the table, with no power: put the nine jumper wires on both boards, join the USB-C board to the amplifier's first two green terminals, and the DROK to the CoreBoard's pins 39 and 37. About 15 cm of wire for each. Once the boards lie in the case, the pins can't be reached.
4. Set the speaker on its four pegs, cones toward the grille.
5. Lay the amplifier face down on its four posts, terminals toward the right side, and fix it with the four M2.5 x 8 screws. Lead its two supply wires along the right wall, below the speaker windows.
6. Lay in the two power boards, parts toward you: the USB-C board between its walls, its socket at the opening marked POWER, and the DROK in the small seat in front of it, wires out at the corners.
7. Plug the speaker into the CoreBoard, and lay the board face down on its four posts, sockets toward the left side. Keep all wires in front of the PLAY key, away from the antenna at the back.
8. Stick the foam on the two bars of the bottom plate, which press the speaker against the grille, and the small bit on the square post for the DROK.
9. Lower the bottom plate. Its two pins go through the board's holes on the antenna side. Don't force it.
10. The two long M2.5 screws first, then the three M3 screws, all just snug. Add the feet.

## Dimensions

**From a source**

| What | Value | Source |
|---|---|---|
| Board outline, hole positions | 65 x 55 mm, 58 x 48 mm | Espressif dimension drawing |
| Mounting holes | 3.0 mm | Espressif drill chart |
| Antenna beyond the board's edge | 6 mm | Espressif drawing |
| Positions of ports, buttons, LED, microphone | read off the same drawing | Espressif DXF/PDF |
| Speaker | 100 x 45 x 21 mm | Waveshare page |
| Memory stick (Samsung BAR Plus) | 15.5 x 12 x 40 mm | Samsung, sister model |
| Amplifier | 65 x 30 mm, 28.5 mm high, 14 mm of it below the board | InnoMaker's product pictures |
| Amplifier's holes | 58 x 23 mm, 2.75 mm | Raspberry Pi Zero, whose outline it has |
| USB-C power board | 27 x 11 mm | Lonely Binary's product pictures |
| 5 V converter | 17.5 x 12 x 4.3 mm | DROK's product pictures |
| CoreBoard's 5 V and ground pins | J2 39 and 40, 37 and 38 | Espressif user guide and schematic |
| Amplifier's jack and terminals | centers 18.5 and 43 mm from the board's end | read off a product photo, so only about 1 mm exact |

**Measured by the owner:** speaker holes 90 x 36 mm between centers, 6 mm across, rings 2 mm thick and 9 mm behind the front; long back edges bevelled 7.5 mm wide each, which leaves 30 mm flat. USB-A socket flush with the board's edge and 13.8 mm high from the board's top, board 1.6 mm thick. BOOT button 2.2 mm high.

**Still to verify with calipers before the full print** (name of the size in the source, value used)

1. Small memory stick, when it arrives: how far it stands out of the socket. About 3 mm of that disappears in the opening. If under 6 mm is left to grip, the wall needs a deeper finger scoop.
2. Ethernet socket, height above the board: must be under 15 mm
3. Amplifier: start of the green terminals (`clamps_at` 28 mm), socket below the board (under 14.7 mm, `amp_stand`)
4. Speaker's real length, width and depth: `spk_l` 100, `spk_w` 45, `thick` 21 mm
5. Distance between the centers of the two cones: `cone_gap` 43 mm, from a photo
6. Housings of both USB-C plugs: must be under 13.5 x 8.5 mm
7. USB-C power board: length with the socket (`pd_l` 27 mm), and that the socket is 3.2 mm high on a 1.6 mm board. Screw terminal: under 14 mm high
8. DROK's height (`buck_h` 4.3 mm). Solder joints on its back must stay within 3 mm of its short ends

The PLAY key has room for a BOOT button up to about 3 mm high (`button_h`); a taller one would be held pressed.

## What the fit test should show

- The board lies flat on the four posts, the plate's pins go through its holes, and both sockets show in the side opening.
- The memory stick goes in fully without touching the opening's edges, and can be pulled out.
- The USB-C cable goes in fully.
- The PLAY key clicks the button and comes back. The LED shows through the lamp opening, and a pin reaches Reset.
- The speaker drops into the gauge over its pegs, and the two rings frame the cones.
- The amplifier lies flat on its four posts. The speaker terminals show in the two windows, and a screwdriver reaches their screws through the slot.
- The two power boards drop into their seats without force, and a USB-C cable goes fully into the POWER socket while a finger holds the board in place. In the full case the bottom plate does that.
